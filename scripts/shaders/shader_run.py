"""Drive a Windows development build and preserve isolated shader discovery evidence."""

import argparse
from datetime import datetime, timezone
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import threading
import time

import shader_cache_trace as trace


ROOT = trace.ROOT
RUNS = ROOT / "out/shader-run/runs"
BUILD = ROOT / "out/build/win-amd64-release"
CATALOGUE = ROOT / "config/graphics_preparation.json"
ROUTE = Path(__file__).with_name("shader_run_route.ps1")
PERFORMANCE = ROUTE.parent.parent / "diagnostics" / "matched_performance.py"
PM4_CAPTURE = PERFORMANCE.with_name("pm4_capture.py")
RENDER_PID = re.compile(r"crash_diagnostics: pid=(\d+) fatal native exceptions")
SHUTDOWN = re.compile(r"Title (?:shutdown completed|terminated)")
PREPARED = re.compile(r"graphics_loading: attempt \d+ released generation \d+ exactly once "
                      r"\((\d+) ms, (\d+) pipelines, ignored=false\)")
LAYER_COUNTS = re.compile(r"graphics_loading: layers .*?records=(\d+)/(\d+)/(\d+)/(\d+)")
PRELOAD = re.compile(r"\b(Vulkan )?shader storage preload succeeded: (\d+) required, "
                     r"(\d+) succeeded", re.IGNORECASE)
READY_DRAW = re.compile(r"shader_run_draw: key=([0-9a-f]{16}) phase=(\d+) frame=(\d+) "
                        r"submission=(\d+) t_us=(\d+)", re.IGNORECASE)
DRAW_WATCH = re.compile(r"shader_run_draw: watching (\d+) Vulkan recipes")
STORES = {"d3d12/rtv": "5841122D.rtv.d3d12.xpso", "d3d12/rov": "5841122D.rov.d3d12.xpso",
          "vulkan/fbo": "5841122D.fbo.vk.xpso", "vulkan/fsi": "5841122D.fsi.vk.xpso"}
SAVE = Path("B13EBABEBABEBABE/5841122D")
SAVE_LOCATIONS = (SAVE, Path("Saved Games") / SAVE)


def run_directory(name):
    if not re.fullmatch(r"[A-Za-z0-9][A-Za-z0-9_-]{0,79}", name):
        raise ValueError("run name must be a short alphanumeric slug")
    return RUNS / name


def write_json(path, value):
    path.write_text(json.dumps(value, indent=2) + "\n", encoding="utf-8")


def command_line(args, run):
    backend, path = args.renderer.split("/")
    variant = 0 if args.route == "retail" else 1
    log_limit_mb = 100
    if args.gpu_timing:
        log_limit_mb = 1024 if args.full_song else 512
    options = {
        "game_data_root": args.game,
        "user_data_root": run / "user-data",
        "update_data_root": run / "updates",
        "launcher_profile": run / "launcher.toml",
        "cache_root": run / "cache",
        "dlc_root": run / ("dlc" if args.dlc else "empty-dlc"),
        "dlc_library": run / "empty-dlc",
        "gpu_backend": backend,
        f"render_target_path_{backend}": path,
        "ultimate_mode": variant,
        "enhancements_skip_offline_dialog": "true",
        "mnk_mode": 1,
        "async_shader_compilation": "true",
        "store_shaders": "true",
        "shader_compile_trace": "true",
        "log_level": "info",
        "log_file": run / "game.log",
        "log_flush_interval": 1,
        # Native timing emits multiple receipts per submission. Keep startup and
        # the song-clock window in the same log for the route and report readers.
        "log_max_file_size_mb": log_limit_mb,
    }
    if variant:
        options["ultimate_payload_root"] = args.game / "ultimate"
    if args.native_2x_msaa:
        options["gpu.xenos.native_2x_msaa"] = "true"
    if args.direct_rgba8_texture_load:
        options["gpu.vulkan.direct_rgba8_texture_load"] = "true"
    if args.resolve_write_through or args.defer_scaled_resolves:
        options[f"gpu.{backend}.resolve_direct_to_texture"] = "true"
    if args.defer_scaled_resolves:
        options["gpu.vulkan.defer_scaled_rgba8_resolves"] = "true"
    if args.compact_rgba8_render_targets:
        options["gpu.xenos.compact_rgba8_render_targets"] = "true"
    if args.bounded_transfer_render_area:
        options["gpu.vulkan.bounded_transfer_render_area"] = "true"
    if args.skip_known_zero_stencil_transfers is not None:
        options["gpu.xenos.skip_known_zero_stencil_transfers"] = (
            "true" if args.skip_known_zero_stencil_transfers else "false")
    if args.shared_memory_snapshot_mb is not None:
        options[f"gpu.{backend}.shared_memory_snapshot_cache_mb"] = args.shared_memory_snapshot_mb
    if args.pace_gpu_ring_wait or args.event_gpu_ring_wait:
        options["blitz.performance.pace_gpu_ring_wait"] = "true"
    if args.event_gpu_ring_wait:
        options["blitz.performance.event_gpu_ring_wait"] = "true"
    if args.guest_fps_limit is not None:
        options["blitz.gpu.fps_limit"] = args.guest_fps_limit
    if args.gpu_timing:
        options["gpu.xenos.gpu_timing"] = "true"
    if args.pm4_capture:
        options.update({"gpu.xenos.pm4_capture": run / "commands.pm4",
                        "gpu.xenos.pm4_capture_phase": args.pm4_phase,
                        "gpu.xenos.pm4_capture_skip_swaps": args.pm4_skip_swaps,
                        "gpu.xenos.pm4_capture_frames": args.pm4_capture})
    if args.perf_window:
        options["probe_framerate"] = "true"
        options["blitz.diagnostics.probe_frame_timing"] = "true"
    return [str(args.build / "rb_blitz.exe"), *(f"--{key}={value}" for key, value in options.items())]


def copy_profile(args, run):
    save = run / "user-data"
    save.mkdir()
    if args.user_data:
        for relative in SAVE_LOCATIONS:
            source = args.user_data / relative
            if source.is_dir():
                shutil.copytree(source, save / relative)
    if args.profile:
        shutil.copy2(args.profile, run / "launcher.toml")
        settings = profile_settings(args.profile)
        if settings.is_file():
            shutil.copy2(settings, run / "settings.toml")
    else:
        (run / "launcher.toml").write_text("schema_version = 1\n", encoding="utf-8")


def profile_settings(profile):
    return profile.with_name("settings.toml" if profile.name == "launcher.toml"
                             else profile.stem + ".game-settings.toml")


def summarize_trace(log, trace_report, checkpoints):
    def checkpoint_at(timestamp):
        return next((record["checkpoint"] for record in reversed(checkpoints)
                     if record.get("trace_us") and record["trace_us"] <= timestamp), None)

    work = {}
    for event in trace_report["events"]:
        name = event["event"]
        if name not in ("guest_pipeline", "translation", "helper_graphics", "helper_compute",
                        "compile_wait", "placeholder"):
            continue
        phase = event["phase"]
        work.setdefault(phase, {}).setdefault(name, []).append({
            "key": event["key"].lower(), "success": event.get("success") == "true",
            "duration_us": event["duration_us"], "end_us": event["end_us"],
            "after_checkpoint": checkpoint_at(event["begin_us"])})
    timings = {record["checkpoint"]: record["trace_us"] for record in checkpoints
               if record.get("trace_us")}
    post_a_to_menu_ms = None
    if "post_a_loading" in timings and "main_menu" in timings:
        post_a_to_menu_ms = (timings["main_menu"] - timings["post_a_loading"]) // 1000
    compile_wait_frames = [frame["duration_us"] for frame in trace_report["long_frames"]
                           if frame["phase"] == "active_song" and any(
                               operation["event"] == "compile_wait"
                               for operation in frame["overlapping_work"])]
    guest_details_incomplete = bool(trace_report["damaged_trace_lines"]) or any(
        key.endswith("/guest_pipeline") and int(counter.get("suppressed", 0))
        for key, counter in trace_report["latest_cumulative_counters"].items())
    preparation = [{"gate_ms": int(ms), "pipelines": int(count)} for ms, count in PREPARED.findall(log)]
    counts = LAYER_COUNTS.findall(log)
    preloads = PRELOAD.findall(log)
    actual_renderer = None
    if preparation and counts and preloads:
        vulkan, required, succeeded = preloads[-1]
        backend = "vulkan" if vulkan else "d3d12"
        matches = [renderer for renderer, count in zip(STORES, counts[-1])
                   if renderer.startswith(backend + "/") and count == required == succeeded]
        if len(matches) == 1 and int(succeeded) == preparation[-1]["pipelines"]:
            actual_renderer = matches[0]
    effective = dict(re.findall(r"shader_trace: config (\w+)=([^\r\n]*)", log))
    gameplay_async = (effective.get("async_shader_compilation") == "true" or
                      "settings_boot: asynchronous shader compilation restored at usable menu" in log)
    settings_id = re.search(r"graphics_loading: post-A native loading gate configured settings=(\w+)", log)
    ready_draws = [{"key": key.lower(), "phase": int(phase), "frame": int(frame),
                    "submission": int(submission), "trace_us": int(timestamp),
                    "after_checkpoint": checkpoint_at(int(timestamp))}
                   for key, phase, frame, submission, timestamp in READY_DRAW.findall(log)]
    watches = [int(count) for count in DRAW_WATCH.findall(log)]
    return {"preparation": preparation, "renderer": actual_renderer, "gameplay_async": gameplay_async,
            "post_a_to_menu_ms": post_a_to_menu_ms,
            "active_song_frame_gaps_overlapping_compile_wait_us": compile_wait_frames,
            "effective_settings": effective, "preparation_settings_id": settings_id[1] if settings_id else None,
            "work": work, "ready_draws": ready_draws, "watched_recipe_count": max(watches, default=0),
            "trace_details_truncated": trace_report["detail_truncated"],
            "guest_pipeline_details_incomplete": guest_details_incomplete,
            "damaged_trace_lines": trace_report["damaged_trace_lines"]}


def close_window(process):
    if process.poll() is not None:
        return process.returncode
    subprocess.run(["powershell.exe", "-NoProfile", "-Command",
                    f"(Get-Process -Id {process.pid} -ErrorAction SilentlyContinue).CloseMainWindow()"],
                   stdin=subprocess.DEVNULL, capture_output=True, timeout=20, check=False)
    return process.wait(timeout=35)


def checkpoint_records(run):
    path = run / "checkpoints.jsonl"
    if not path.is_file():
        return []
    return [json.loads(line) for line in path.read_text(encoding="utf-8-sig").splitlines() if line.strip()]


def rendering_pid(process, log, timeout):
    """The persistent host owns the window. The guest child owns rendering."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline and process.poll() is None:
        try:
            matches = RENDER_PID.findall(log.read_text(encoding="utf-8", errors="replace"))
        except (FileNotFoundError, PermissionError):
            matches = []
        if matches:
            return int(matches[0])
        time.sleep(.25)
    raise ValueError("game log did not identify the rendering process before the benchmark route")


def run_game(args):
    if sys.platform != "win32":
        raise ValueError("the live route adapter requires Windows")
    run = run_directory(args.name)
    if not run.resolve().is_relative_to(ROOT / "out"):
        raise ValueError("the run directory must stay under the development output root")
    for path in (args.game / "default.xex", args.build / "rb_blitz.exe", args.profile,
                 args.user_data, args.dlc, ROUTE, args.catalogue, args.presentmon):
        if path is not None and not path.exists():
            raise ValueError(f"missing input: {path}")
    if args.route != "retail" and not (args.game / "ultimate/gen/patch_xbox.hdr").is_file():
        raise ValueError("the Ultimate route requires an installed Ultimate payload")
    if args.user_data and run.is_relative_to(args.user_data):
        raise ValueError("run output must be outside the input save root")
    if args.dlc and (not args.dlc.is_dir() or run.is_relative_to(args.dlc)):
        raise ValueError("DLC input must be a fixture directory outside the run output")
    binaries = trace.runtime_binary_inventory(args.build)
    staged_catalogue = args.build / "graphics-preparation.json"
    if staged_catalogue.read_bytes() != args.catalogue.read_bytes():
        raise ValueError("the staged graphics catalogue differs from the selected manifest; rebuild first")
    normalized = args.catalogue.read_bytes().replace(b"\r\n", b"\n")
    if normalized not in (args.build / "rb_blitz.exe").read_bytes():
        raise ValueError("the executable does not embed the selected manifest; rebuild first")
    catalogue_sha = trace.digest(args.catalogue)
    content = {str(path.relative_to(args.game)): trace.digest(path) for path in
               (args.game / "default.xex", args.game / "gen/main_xbox.hdr",
                args.game / "gen/patch_xbox.hdr", args.game / "ultimate/default.xex",
                args.game / "ultimate/gen/patch_xbox.hdr") if path.is_file()}
    fixture = {"song": args.song_name, "row": args.song_row, "route": args.route,
               "dlc": trace.inventory(args.dlc) if args.dlc else None,
               "powerup": args.route == "pilot" and not args.no_powerup,
               "venue_seconds": args.venue_seconds}
    if args.native_2x_msaa:
        fixture["native_2x_msaa_requested"] = True
    if args.direct_rgba8_texture_load:
        fixture["direct_rgba8_texture_load_requested"] = True
    if args.resolve_write_through or args.defer_scaled_resolves:
        fixture["resolve_write_through_requested"] = True
    if args.defer_scaled_resolves:
        fixture["deferred_scaled_resolves_requested"] = True
    if args.compact_rgba8_render_targets:
        fixture["compact_rgba8_render_targets_requested"] = True
    if args.bounded_transfer_render_area:
        fixture["bounded_transfer_render_area_requested"] = True
    if args.skip_known_zero_stencil_transfers is not None:
        fixture["skip_known_zero_stencil_transfers_requested"] = args.skip_known_zero_stencil_transfers
    if args.shared_memory_snapshot_mb is not None:
        fixture["shared_memory_snapshot_mb"] = args.shared_memory_snapshot_mb
    if args.pace_gpu_ring_wait or args.event_gpu_ring_wait:
        fixture["gpu_ring_wait_pacing_requested"] = True
    if args.event_gpu_ring_wait:
        fixture["gpu_ring_event_wait_requested"] = True
    if args.guest_fps_limit is not None:
        fixture["guest_fps_limit"] = args.guest_fps_limit
    if args.gpu_timing:
        fixture["gpu_timing_requested"] = True
    if args.thread_cpu:
        fixture["thread_cpu_requested"] = True
    if args.through_results:
        fixture["through_results"] = True
    if args.full_song:
        fixture["full_song"] = True
    if args.pm4_capture:
        fixture["pm4_capture"] = dict(frames=args.pm4_capture, phase=args.pm4_phase,
                                      skip_swaps=args.pm4_skip_swaps)
    if args.profile:
        fixture["profile_sha256"] = trace.digest(args.profile)
        settings = profile_settings(args.profile)
        if settings.is_file():
            fixture["settings_sha256"] = trace.digest(settings)
    if args.user_data:
        fixture["initial_saves"] = {location.as_posix(): trace.inventory(args.user_data / location)
                                    for location in SAVE_LOCATIONS}
    if args.perf_window:
        fixture["perf_window"] = args.perf_window
    identity = {"binaries": binaries, "catalogue_sha256": catalogue_sha,
                "renderer_requested": args.renderer, "content": content, "fixture": fixture}
    warm_cache = None
    if args.warm_from:
        previous = run_directory(args.warm_from)
        previous_record = json.loads((previous / "run.json").read_text(encoding="utf-8"))
        def cache_inputs(recorded):
            # The upload cache and stencil transfer skip affect copies and internal
            # transfer draws. Both leave guest shader recipes compatible.
            same_shader_recipes = {"venue_seconds", "perf_window", "gpu_timing_requested",
                                   "thread_cpu_requested", "pm4_capture", "through_results", "full_song",
                                   "shared_memory_snapshot_mb", "skip_known_zero_stencil_transfers_requested"}
            return {**recorded, "fixture": {key: value for key, value in recorded["fixture"].items()
                                            if key not in same_shader_recipes}}
        if (cache_inputs(previous_record["identity"]) != cache_inputs(identity) or
                previous_record["status"] != "complete"):
            raise ValueError("warm runs require a completed run with matching binaries and fixture")
        warm_cache = previous / "after-cache/shaders"
        if not warm_cache.is_dir():
            raise ValueError("warm run source has no collected shader stores")

    run.mkdir(parents=True)
    copy_profile(args, run)
    if args.dlc:
        shutil.copytree(args.dlc, run / "dlc")
    for path in ("cache", "updates", "empty-dlc"):
        (run / path).mkdir()
    if warm_cache:
        shutil.copytree(warm_cache, run / "cache/shaders")
        for store in warm_cache.rglob("*.xpso"):
            target = run / "before-cache/shaders" / store.relative_to(warm_cache)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(store, target)

    argv = command_line(args, run)
    manifest = {"schema": 1, "status": "running", "identity": identity,
                "started_utc": datetime.now(timezone.utc).isoformat(), "argv": argv,
                "warm_from": args.warm_from, "driver_cache": args.driver_cache,
                "watch_keys": args.watch_key}
    if args.perf_window or args.pm4_capture:
        tools = [Path(__file__), ROUTE]
        if args.perf_window:
            tools.append(PERFORMANCE)
            if args.presentmon_guest_frames:
                tools.append(PERFORMANCE.with_name("presented_guest_frames.py"))
        if args.pm4_capture:
            tools.append(PM4_CAPTURE)
        manifest["diagnostic_tool_sha256"] = {path.name: trace.digest(path) for path in tools}
    write_json(run / "run.json", manifest)
    shutil.copy2(args.catalogue, run / "input-catalogue.json")
    env = dict(os.environ, RBBLITZ_SHADER_RUN="1", RBBLITZ_PROBE_PAD_FILE=str(run / "pad.txt"),
               RBBLITZ_SHADER_RUN_POWERUP="1" if fixture["powerup"] else "0",
               REX_SHADER_DRAW_TRACE_KEYS=",".join(args.watch_key))
    peak = 0
    closed = False
    route_status = None
    failure = None
    performance_capture = None
    print(run, flush=True)
    with (run / "process.log").open("wb") as output:
        try:
            process = subprocess.Popen(argv, cwd=args.build, env=env, stdout=output,
                                       stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
        except OSError as error:
            manifest.update(status="partial", failure=str(error))
            write_json(run / "run.json", manifest)
            raise
        manifest["pid"] = process.pid
        write_json(run / "run.json", manifest)

        def sample_memory():
            nonlocal peak
            if args.perf_window:
                return  # The matched sampler already records render-process memory.
            try:
                import psutil
                child = psutil.Process(process.pid)
                while not stop_memory.wait(0.25):
                    sampled = 0
                    for member in [child, *child.children(recursive=True)]:
                        try:
                            sampled += member.memory_info().rss
                        except psutil.Error:
                            continue
                    peak = max(peak, sampled)
            except ImportError:
                return
            except psutil.Error:
                return

        stop_memory = threading.Event()
        sampler = threading.Thread(target=sample_memory)
        sampler.start()
        try:
            if args.perf_window:
                pid = rendering_pid(process, run / "game.log", args.state_timeout)
                manifest["rendering_pid"] = pid
                write_json(run / "run.json", manifest)
                command = [sys.executable, str(PERFORMANCE), "capture", "--pid", str(pid),
                           "--gpu-engines", "--duration", str(args.timeout + 60),
                           "--output", str(run / "performance-capture")]
                if args.presentmon:
                    command.extend(["--presentmon", str(args.presentmon)])
                if args.presentmon_guest_frames:
                    command.append("--presentmon-guest-frames")
                if args.thread_cpu:
                    command.append("--thread-cpu")
                with (run / "performance-capture.log").open("wb") as perf_log:
                    performance_capture = subprocess.Popen(command, stdout=perf_log,
                                                          stderr=subprocess.STDOUT, stdin=subprocess.DEVNULL)
            adapter = ["powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", str(ROUTE),
                       "-ProcessId", str(process.pid), "-LogPath", str(run / "game.log"),
                       "-OutDir", str(run), "-Route", args.route, "-SongName", args.song_name,
                       "-SongRow", str(args.song_row), "-TimeoutSec", str(args.state_timeout)]
            if args.no_powerup:
                adapter.append("-NoPowerup")
            if args.venue_seconds:
                adapter.extend(["-VenueSeconds", str(args.venue_seconds)])
            if args.perf_window:
                adapter.extend(["-PerformanceEndSeconds", str(math.ceil(args.perf_window[1]))])
            if args.through_results:
                adapter.append("-CaptureThroughResults")
            if args.full_song:
                adapter.append("-FullSong")
            with (run / "route.log").open("wb") as route_log:
                route_status = subprocess.run(adapter, timeout=args.timeout, env=env,
                                              stdout=route_log, stderr=subprocess.STDOUT).returncode
        except (OSError, ValueError, subprocess.TimeoutExpired) as error:
            failure = str(error)
        finally:
            try:
                closed = close_window(process) == 0
            except (OSError, subprocess.TimeoutExpired):
                process.kill()
                process.wait()
            finally:
                stop_memory.set()
                sampler.join()
    if performance_capture:
        try:
            manifest["performance_capture_exit"] = performance_capture.wait(timeout=35)
        except subprocess.TimeoutExpired:
            performance_capture.terminate()
            manifest["performance_capture_exit"] = performance_capture.wait(timeout=5)
        command = [sys.executable, str(PERFORMANCE), "song", "--capture", str(run / "performance-capture"),
                   "--log", str(run / "game.log"), "--window", *(str(bound) for bound in args.perf_window),
                   "--output", str(run / "performance.json")]
        guest_frames = run / "user-data/Diagnostics/guest-frame-timing.csv"
        if guest_frames.is_file():
            command.extend(["--guest-frames", str(guest_frames)])
        if args.gpu_timing:
            command.append("--gpu-timing")
        if args.full_song:
            command.extend(["--full-song-checkpoints", str(run / "checkpoints.jsonl")])
        with (run / "performance-report.log").open("wb") as perf_log:
            result = subprocess.run(command, stdout=perf_log, stderr=subprocess.STDOUT, check=False)
        manifest["performance_report_exit"] = result.returncode
        if args.full_song and result.returncode and not failure:
            failure = "the full-song performance report was incomplete or unavailable"
        if args.gpu_timing and not result.returncode:
            report = json.loads((run / "performance.json").read_text(encoding="utf-8"))
            primary_report = report["full_song_route"] if args.full_song else report
            manifest["native_gpu_timing_status"] = primary_report["gpu_timing"]["status"]
    if args.pm4_capture:
        command = [sys.executable, str(PM4_CAPTURE), str(run / "commands.pm4"), "--require-complete",
                   "--output", str(run / "pm4.json")]
        with (run / "pm4-report.log").open("wb") as pm4_log:
            result = subprocess.run(command, stdout=pm4_log, stderr=subprocess.STDOUT, check=False)
        manifest["pm4_capture_exit"] = result.returncode
        if result.returncode and not failure:
            failure = "the requested PM4 capture was incomplete or unavailable"

    log_path = run / "game.log"
    try:
        log = log_path.read_text(encoding="utf-8", errors="replace") if log_path.is_file() else ""
        checkpoints = checkpoint_records(run)
        portable = run / "cache/shaders"
        if portable.is_dir():
            shutil.copytree(portable, run / "after-cache/shaders")
        stores = sorted((run / "after-cache").rglob("*.xpso"))
        trace_report = trace.report_file(log_path, run / "trace.json", include_events=True) if log else None
        observations = summarize_trace(log, trace_report, checkpoints) if trace_report else {}
    except (OSError, ValueError, KeyError) as error:
        manifest.update(status="partial", process_exit=process.returncode, failure=str(error))
        write_json(run / "run.json", manifest)
        raise
    active_run = any((run / "discoveries.jsonl").as_posix().lower() in line.replace("\\", "/").lower()
                     for line in log.splitlines()
                     if "shader_coverage: collecting unprepared recipes in" in line)
    renderer_store = [store for store in stores if store.name == STORES[args.renderer]]
    if args.watch_key and observations.get("watched_recipe_count") != len(args.watch_key) and not failure:
        failure = "the renderer did not confirm the requested Vulkan recipe watch"
    complete = bool(failure is None and route_status == 0 and checkpoints and renderer_store and
                    observations.get("renderer") == args.renderer and
                    observations.get("gameplay_async") and active_run and
                    closed and SHUTDOWN.search(log))
    manifest.update(status="complete" if complete else "partial", route_exit=route_status,
                    clean_shutdown=bool(closed and SHUTDOWN.search(log)), process_exit=process.returncode,
                    capture_active=active_run, failure=failure, observations=observations,
                    peak_working_set_bytes=peak or None, checkpoints=len(checkpoints),
                    stores=[str(path.relative_to(run)) for path in stores],
                    finished_utc=datetime.now(timezone.utc).isoformat())
    write_json(run / "run.json", manifest)
    print(f"{manifest['status']}: {len(checkpoints)} checkpoints, {len(stores)} stores, "
          f"route exit {route_status}, clean shutdown {manifest['clean_shutdown']}")
    return 0 if complete else 2


def compare_runs(argv):
    parser = argparse.ArgumentParser(description="Compare two completed runs of the same fixture.")
    parser.add_argument("baseline")
    parser.add_argument("candidate")
    args = parser.parse_args(argv)

    def load(name):
        run = run_directory(name)
        result = json.loads((run / "run.json").read_text(encoding="utf-8"))
        if result["status"] != "complete":
            raise ValueError(f"incomplete discovery run: {name}")
        return result, json.loads((run / "input-catalogue.json").read_text(encoding="utf-8"))

    before, original = load(args.baseline)
    after, updated = load(args.candidate)
    for key in ("content", "fixture", "renderer_requested"):
        if before["identity"][key] != after["identity"][key]:
            raise ValueError(f"fixture mismatch: {key}")
    if bool(before["warm_from"]) != bool(after["warm_from"]):
        raise ValueError("compare two cold application caches or two warm application caches")
    if before["driver_cache"] != after["driver_cache"]:
        raise ValueError("compare runs with matching driver cache conditions")
    runtime_before, runtime_after = [{name: fingerprint for name, fingerprint in run["identity"]["binaries"].items()
                                     if name != "rb_blitz.exe"} for run in (before, after)]
    if runtime_before != runtime_after:
        raise ValueError("compare runs with matching renderer and runtime modules")
    if before["observations"]["preparation_settings_id"] != after["observations"]["preparation_settings_id"]:
        raise ValueError("compare runs with matching pipeline-affecting settings")
    renderer = before["identity"]["renderer_requested"]
    for key in ("gpu_backend", "render_target_path_d3d12", "render_target_path_vulkan",
                "draw_resolution_scale_x", "draw_resolution_scale_y"):
        if before["observations"]["effective_settings"].get(key) != after["observations"]["effective_settings"].get(key):
            raise ValueError(f"effective setting mismatch: {key}")
    baseline_keys = {recipe["hash"] for recipe in original["paths"][renderer]}
    additions = {recipe["hash"] for recipe in updated["paths"][renderer]} - baseline_keys

    def keys(run, post_a):
        return {event["key"] for phase, events in run["observations"]["work"].items()
                if (phase == "post_a_loading") == post_a
                for event in events.get("guest_pipeline", []) if event["success"]}

    demand_before, demand_after = keys(before, False), keys(after, False)
    prepared = keys(after, True)
    missing_details = after["observations"]["guest_pipeline_details_incomplete"]
    shifted = set() if missing_details else additions & (demand_before & prepared - demand_after)
    preloads = {event["key"]: event.get("end_us") for event in
                after["observations"]["work"].get("post_a_loading", {}).get("guest_pipeline", [])
                if event["success"]}
    ready_draws = after["observations"].get("ready_draws", [])
    ready_after_preload = {event["key"] for event in ready_draws
                          if preloads.get(event["key"]) and preloads[event["key"]] <= event["trace_us"]}
    result = {"renderer": renderer, "added_keys": sorted(additions),
              "observed_shift_to_preparation": sorted(shifted),
              "verified_shift_to_ready_draw": sorted(shifted & ready_after_preload),
              "unattributed_additions": sorted(additions - shifted),
              "baseline_demand_keys": sorted(demand_before), "candidate_demand_keys": sorted(demand_after),
              "candidate_ready_draws": ready_draws,
              "baseline_preparation": before["observations"]["preparation"],
              "candidate_preparation": after["observations"]["preparation"],
              "post_a_to_menu_ms": [before["observations"]["post_a_to_menu_ms"],
                                    after["observations"]["post_a_to_menu_ms"]],
              "peak_working_set_bytes": [before["peak_working_set_bytes"], after["peak_working_set_bytes"]],
              "active_song_frame_gaps_overlapping_compile_wait_us": [
                  run["observations"]["active_song_frame_gaps_overlapping_compile_wait_us"]
                  for run in (before, after)],
              "driver_cache": [before["driver_cache"], after["driver_cache"]],
              "trace_details_truncated": [before["observations"]["trace_details_truncated"],
                                          after["observations"]["trace_details_truncated"]]}
    print(json.dumps(result, indent=2))
    return 0


def main(argv=None):
    argv = sys.argv[1:] if argv is None else argv
    if argv[:1] == ["compare"]:
        try:
            return compare_runs(argv[1:])
        except (OSError, ValueError, KeyError) as error:
            print(f"shader run comparison: {error}", file=sys.stderr)
            return 1
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("name")
    parser.add_argument("--build", type=Path, default=BUILD)
    parser.add_argument("--game", type=Path, default=ROOT / "game")
    parser.add_argument("--user-data", type=Path, help="optional source of disposable save fixtures")
    parser.add_argument("--profile", type=Path, help="optional source launcher profile")
    parser.add_argument("--catalogue", type=Path, default=CATALOGUE, help="manifest embedded in the build")
    parser.add_argument("--dlc", type=Path, help="optional local DLC fixture directory")
    parser.add_argument("--renderer", choices=("d3d12/rtv", "d3d12/rov", "vulkan/fbo", "vulkan/fsi"),
                        default="d3d12/rtv")
    parser.add_argument("--route", choices=("pilot", "venue", "retail"), default="pilot")
    parser.add_argument("--song-name", default="ONE WEEK")
    parser.add_argument("--song-row", type=int, default=2)
    parser.add_argument("--no-powerup", action="store_true", help="run pilot navigation without the effect")
    parser.add_argument("--native-2x-msaa", action="store_true",
                        help="allow native 2x host backing on a supported renderer")
    parser.add_argument("--direct-rgba8-texture-load", action="store_true",
                        help="write eligible Vulkan RGBA8 texture reloads directly into images")
    parser.add_argument("--resolve-write-through", action="store_true",
                        help="refresh a matching resolved RGBA8 texture during the host resolve")
    parser.add_argument("--defer-scaled-resolves", action="store_true",
                        help="hold eligible 2x Vulkan resolves in the native texture until needed")
    parser.add_argument("--compact-rgba8-render-targets", action="store_true",
                        help="allocate eligible RGBA8 render targets at their initial row capacity")
    parser.add_argument("--bounded-transfer-render-area", action="store_true",
                        help="bound Vulkan FBO transfer and clear passes to the edited region")
    parser.add_argument("--skip-known-zero-stencil-transfers", action=argparse.BooleanOptionalAction,
                        help="skip stencil redraws for ownership transfers from proven zero stencil")
    parser.add_argument("--shared-memory-snapshot-mb", type=int, metavar="MIB",
                        help="set the renderer's exact upload snapshot budget from 0 to 128 MiB")
    parser.add_argument("--pace-gpu-ring-wait", action="store_true",
                        help="enable pacing for the verified guest GPU ring wait")
    parser.add_argument("--event-gpu-ring-wait", action="store_true",
                        help="pace the guest GPU ring wait with its shader event wakeup")
    parser.add_argument("--guest-fps-limit", type=int, choices=(30, 60),
                        help="select the title's guest update cap for fixed-work comparisons")
    parser.add_argument("--sample-seconds", "--venue-seconds", dest="venue_seconds", type=int, default=0,
                        help="end an Ultimate route after sampling this many seconds of gameplay")
    parser.add_argument("--warm-from", help="name of a completed run with matching inputs")
    parser.add_argument("--perf-window", type=float, nargs=2, metavar=("BEGIN", "END"),
                        help="collect process and GPU counters over a guest song-clock interval")
    parser.add_argument("--gpu-timing", action="store_true",
                        help="record GPU query timing and PM4 work counters with --perf-window")
    parser.add_argument("--thread-cpu", action="store_true",
                        help="sample named thread CPU running time with --perf-window")
    finish = parser.add_mutually_exclusive_group()
    finish.add_argument("--through-results", action="store_true",
                        help="keep capture through pause, resume and Results after --perf-window")
    finish.add_argument("--full-song", action="store_true",
                        help="capture an uninterrupted song through verified Results with --perf-window")
    parser.add_argument("--pm4-capture", type=int, choices=range(1, 9), metavar="FRAMES",
                        help="capture 1 to 8 guest frame intervals and their initial registers")
    parser.add_argument("--pm4-phase", choices=("any", "boot", "menu", "active_song", "paused"),
                        default="active_song", help="phase that arms the PM4 capture")
    parser.add_argument("--pm4-skip-swaps", type=int, default=0,
                        help="number of swaps in the selected phase to skip before PM4 capture")
    parser.add_argument("--presentmon", type=Path, help="optional pinned PresentMon executable for --perf-window")
    parser.add_argument("--presentmon-guest-frames", action="store_true",
                        help="correlate Windows Vulkan guest swaps, native presents and ETW display observations")
    parser.add_argument("--watch-key", action="append", default=[], metavar="HASH",
                        help="record submitted ready draws for a Vulkan recipe, repeatable")
    parser.add_argument("--driver-cache", choices=("uncontrolled", "cold", "warm"), default="uncontrolled")
    parser.add_argument("--timeout", type=int, default=900, help="route duration limit in seconds")
    parser.add_argument("--state-timeout", type=int, default=180, help="non-song checkpoint limit in seconds")
    args = parser.parse_args(argv)
    if not 2 <= args.song_row <= 2000 or args.timeout < 30 or not 1 <= args.state_timeout <= 900:
        parser.error("invalid song row or timeout; select a named song and a bounded checkpoint timeout")
    if not 0 <= args.venue_seconds <= 420 or (args.venue_seconds and args.route == "retail"):
        parser.error("--sample-seconds requires an Ultimate route and must be between 0 and 420")
    if args.perf_window and (not 0 <= args.perf_window[0] < args.perf_window[1] <= 400 or args.venue_seconds):
        parser.error("--perf-window requires increasing song-clock bounds up to 400 and replaces --sample-seconds")
    if args.presentmon and not args.perf_window:
        parser.error("--presentmon requires --perf-window")
    if args.presentmon_guest_frames and not (
            args.presentmon and args.gpu_timing and args.renderer.startswith("vulkan/")):
        parser.error("--presentmon-guest-frames requires Vulkan, --presentmon and --gpu-timing")
    if (args.gpu_timing or args.thread_cpu or args.through_results or args.full_song) and not args.perf_window:
        parser.error("--gpu-timing, --thread-cpu, --through-results and --full-song require --perf-window")
    if not 0 <= args.pm4_skip_swaps <= 20000:
        parser.error("--pm4-skip-swaps must be between 0 and 20000")
    if args.direct_rgba8_texture_load and not args.renderer.startswith("vulkan/"):
        parser.error("--direct-rgba8-texture-load requires a Vulkan renderer")
    if args.resolve_write_through and args.renderer not in ("d3d12/rtv", "vulkan/fbo"):
        parser.error("--resolve-write-through requires D3D12 RTV or Vulkan FBO")
    if args.defer_scaled_resolves and args.renderer != "vulkan/fbo":
        parser.error("--defer-scaled-resolves requires Vulkan FBO")
    if args.compact_rgba8_render_targets and args.renderer not in ("d3d12/rtv", "vulkan/fbo"):
        parser.error("--compact-rgba8-render-targets requires D3D12 RTV or Vulkan FBO")
    if args.bounded_transfer_render_area and args.renderer != "vulkan/fbo":
        parser.error("--bounded-transfer-render-area requires Vulkan FBO")
    if args.skip_known_zero_stencil_transfers and args.renderer not in ("d3d12/rtv", "vulkan/fbo"):
        parser.error("--skip-known-zero-stencil-transfers requires D3D12 RTV or Vulkan FBO")
    if args.shared_memory_snapshot_mb is not None and not 0 <= args.shared_memory_snapshot_mb <= 128:
        parser.error("--shared-memory-snapshot-mb requires a budget from 0 to 128")
    if (len(args.watch_key) > 128 or any(not re.fullmatch(r"[0-9a-fA-F]{16}", key) for key in args.watch_key)
            or (args.watch_key and not args.renderer.startswith("vulkan/"))):
        parser.error("--watch-key accepts up to 128 Vulkan portable hashes of 16 hexadecimal digits each")
    args.watch_key = list(dict.fromkeys(key.lower() for key in args.watch_key))
    for field in ("build", "game", "user_data", "profile", "catalogue", "dlc", "presentmon"):
        path = getattr(args, field)
        if path is not None:
            setattr(args, field, path.resolve())
    try:
        return run_game(args)
    except (OSError, ValueError, subprocess.SubprocessError) as error:
        print(f"shader run: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())
