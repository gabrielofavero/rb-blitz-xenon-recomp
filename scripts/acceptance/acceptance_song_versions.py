# SPDX-License-Identifier: GPL-2.0-only
"""Verify grouping and both picker actions on an inactive Windows desktop."""

import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile
import time


ROOT = Path(__file__).resolve().parents[2]
DIAGNOSTICS = ROOT / "scripts/diagnostics"
BUILD = ROOT / "out/build/win-amd64-release"
TITLE = r"splash_screen/splash_panel/(?:start\.but|continue\.ihp)/stable"
MENU = r"splash_screen/splash_panel/start\.lst/stable"
LIBRARY = r"song_select_screen/song_select_panel/songs\.lst/stable"
PICKER = r"song_select_screen/song_select_panel/song_search\.lst/stable"
MANAGE = r"song_select_screen/rbbz_song_manage_panel/[^/ ]*/stable"
NEXT = r"(?:powerup_select_screen|loading_screen)/[^/ ]+/[^/ ]*/stable"
# The narrow list font occasionally loses the final D in OCR.
SONG = r"TWO\s*FACED?\b"
RB3 = SONG + r"[^|\n]{0,18}RB\s*3"
PACKAGES = ("Linkin Park - Two Faced", "Linkin Park - Two Faced (RB3 Version)")
A, B, X, DOWN = 0x1000, 0x2000, 0x4000, 0x0002


def write_request(path, text):
    pending = path.with_suffix(".pending")
    pending.write_text(text, encoding="ascii")
    for _ in range(20):
        try:
            pending.replace(path)
            return
        except PermissionError:
            time.sleep(0.05)
    raise RuntimeError(f"Could not write {path.name}")


class Run:
    def __init__(self, scratch, evidence):
        self.scratch, self.evidence = scratch, evidence
        self.control = scratch / "control"
        self.log = scratch / "game.log"
        self.pad = scratch / "pad.txt"
        self.capture_file = scratch / "capture.txt"
        self.pad_serial, self.capture_serial = 0, 0
        self.process = None
        self.main_menu_text = ""

    def read_log(self):
        try:
            return self.log.read_text(encoding="utf-8", errors="replace")
        except (FileNotFoundError, PermissionError):
            return ""

    def until(self, predicate, description, timeout=40):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                raise RuntimeError(f"Game launcher exited with {self.process.returncode}")
            if result := predicate():
                return result
            time.sleep(0.12)
        raise RuntimeError(f"Timed out waiting for {description}")

    def context(self):
        states = re.findall(r"shader_trace: ui_context=(\S+)", self.read_log())
        return states[-1] if states else ""

    def screen(self, pattern, timeout=40):
        return self.until(lambda: re.fullmatch(pattern, self.context()), pattern, timeout)

    def tap(self, mask):
        self.pad_serial += 1
        write_request(self.pad, f"{self.pad_serial} 0x{mask:04x}\n")
        receipt = f"diagnostic pad serial {self.pad_serial} buttons 0x{mask:04x}"
        self.until(lambda: receipt in self.read_log(), receipt, 12)
        time.sleep(0.28)

    def capture(self, name, retain=True, song_card=False, crop=None):
        self.capture_serial += 1
        write_request(self.capture_file, f"{self.capture_serial}\n")
        frame = self.scratch / f"frame-{self.capture_serial}.png"

        def completed_frame():
            try:
                with frame.open("rb") as picture:
                    picture.seek(16)
                    size = picture.read(8)
                    picture.seek(-12, os.SEEK_END)
                    if picture.read(12)[4:8] == b"IEND" and len(size) == 8:
                        return struct.unpack(">II", size)
            except OSError:
                return None

        width, height = self.until(completed_frame, "guest frame", 20)
        command = [
            "powershell.exe", "-NoProfile", "-ExecutionPolicy", "Bypass", "-File",
            str(DIAGNOSTICS / "ocr_image.ps1"), "-Path", str(frame),
        ]
        if callable(crop):
            crop = crop(frame, width, height)
        if crop is not None:
            command.extend(["-Crop", ",".join(map(str, crop))])
        elif song_card:
            crop = (width // 2, height // 7, width // 2, 5 * height // 7)
            command.extend(["-Crop", ",".join(map(str, crop))])
        elif width > 2000 or height > 2000:
            command.extend(["-GrayscaleScale", "1"])
        text = subprocess.check_output(command, encoding="utf-8", errors="replace", timeout=25).upper()
        if retain:
            shutil.copyfile(frame, self.evidence / f"{name}.png")
            (self.evidence / f"{name}.txt").write_text(text, encoding="utf-8")
        frame.unlink()
        return text

    def start(self, edition, backend, group, dlc, timeout, toggle=False, *, indexed=False, cache=None):
        profile = self.scratch / "profile"
        cache = cache or profile / "cache"
        env = dict(os.environ, RBBLITZ_SHADER_RUN="1", SDL_AUDIODRIVER="dummy",
                   RBBLITZ_PROBE_PAD_FILE=str(self.pad), RBBLITZ_PROBE_CAPTURE_FILE=str(self.capture_file))
        command = [
            sys.executable, str(DIAGNOSTICS / "run_background_windows.py"),
            "--control-dir", str(self.control), "--working-directory", str(BUILD),
            "--timeout", str(timeout), "--", str(BUILD / "rb_blitz.exe"),
            f"--game_data_root={ROOT / 'game'}", f"--launcher_profile={profile / 'settings.toml'}",
            f"--user_data_root={profile}", f"--cache_root={cache}", f"--dlc_root={dlc}",
            f"--log_file={self.log}", f"--gpu_backend={backend}", f"--ultimate_mode={int(edition == 'ultimate')}",
            "--window_width=1280", "--window_height=720", "--fullscreen=false", "--audio_mute=true",
            "--input_backend=none", "--no_mouse_ui_nav", "--enhancements_skip_offline_dialog=true",
            "--enhancements_refresh_music_library=true", "--log_level=info", "--log_flush_interval=1",
        ]
        if indexed:
            command.extend(["--dlc_yarg_scan=true", "--dlc_scan_threads=8",
                            "--enhancements_menu_dlc_songs=true"])
        if not group:
            command.append("--group_song_versions=false")
        if toggle:
            command.append("--settings_help_size=biggest")
        profile.mkdir()
        with (self.scratch / "launcher.log").open("w", encoding="utf-8") as log:
            self.process = subprocess.Popen(command, env=env, stdout=log, stderr=subprocess.STDOUT,
                                            creationflags=subprocess.CREATE_NO_WINDOW)

    def stop(self):
        if not self.process:
            return
        if self.process.poll() is None:
            if self.control.is_dir():
                (self.control / "stop").touch()
            try:
                self.process.wait(timeout=12)
            except subprocess.TimeoutExpired:
                self.process.kill()
                self.process.wait(timeout=5)
        receipt = self.control / "background.json"
        if receipt.exists():
            shutil.copyfile(receipt, self.evidence / "desktop.json")
        relevant = [line for line in self.read_log().splitlines()
                    if re.search(r"shader_trace: ui_context=|song_versions:|hot_apply:|ultimate: payload|fatal", line, re.I)]
        (self.evidence / "route.log").write_text("\n".join(relevant) + "\n", encoding="utf-8")

    def enter_library(self, menu_timeout=180, during_loading=None, before_library=None):
        initial = self.until(
            lambda: self.context() if re.fullmatch(
                TITLE + r"|autosave_warning_screen/[^/ ]+/[^/ ]*/stable|" + MENU, self.context()) else "",
            "title or autosave warning", 135)
        if initial.startswith("autosave_warning_screen/"):
            self.tap(A)
            self.screen(TITLE)
        if initial != MENU:
            self.tap(A)
        if during_loading:
            during_loading()
        self.screen(MENU, menu_timeout)
        receipt = json.loads((self.control / "background.json").read_text(encoding="utf-8"))
        if receipt["input_desktop_before"] != receipt["input_desktop_after_launch"]:
            raise RuntimeError("The active Windows desktop changed")
        self.main_menu_text = self.capture("menu")
        if before_library:
            before_library()
        self.tap(A)
        self.screen(LIBRARY)

    def find_song(self):
        for _ in range(35):
            text = self.capture("locate", retain=False, song_card=True)
            if re.search(r"LINKIN\s*PARK", text):
                return
            self.tap(DOWN)
        raise RuntimeError("Two Faced was not found in the library")

    def check_picker(self, name, expect_manage):
        self.screen(PICKER)
        time.sleep(0.8)
        text = self.capture(name)
        if len(re.findall(SONG, text)) < 2 or not re.search(RB3, text):
            raise RuntimeError(f"The picker did not show both full titles: {text}")
        if ("MANAGE" in text) != expect_manage:
            raise RuntimeError(f"Unexpected Manage shortcut: {text}")

    def exercise(self, grouped):
        library = self.capture("library")
        if not re.search(SONG, library) or bool(re.search(RB3, library)) == grouped:
            raise RuntimeError(f"Unexpected library rows: {library}")
        if not grouped:
            self.tap(X)
            self.screen(MANAGE)
            self.capture("ungrouped-manage")
            return

        self.tap(X)
        self.check_picker("from-manage", expect_manage=False)
        self.tap(X)
        self.screen(PICKER)
        self.tap(DOWN)
        self.tap(A)
        self.screen(MANAGE)
        version = self.capture("manage-rb3")
        if not re.search(RB3, version):
            raise RuntimeError(f"Manage opened a different version: {version}")
        self.tap(B)
        self.screen(PICKER)
        self.tap(B)
        self.screen(LIBRARY)
        self.tap(A)
        self.check_picker("from-select", expect_manage=True)
        self.tap(X)
        self.screen(MANAGE)
        self.capture("manage-original")
        self.tap(B)
        self.screen(PICKER)
        self.tap(A)
        self.screen(NEXT)
        self.capture("continue-to-play")

    def toggle_in_game(self):
        self.tap(B)
        self.screen(MENU)
        rows = [line.strip() for line in self.main_menu_text.splitlines()]
        play = rows.index("PLAY")
        help_row = next(i for i, line in enumerate(rows) if re.search(r"HELP.{0,6}OPTIONS", line))
        for _ in range(help_row - play):
            self.tap(DOWN)
        self.tap(A)
        self.screen(r"settings_screen/[^/ ]+/[^/ ]*/stable")
        self.tap(A)
        self.screen(r"settings_general_screen/[^/ ]+/[^/ ]*/stable")
        for _ in range(4):
            self.tap(DOWN)
        self.tap(A)
        self.screen(r"settings_rhythmverse_screen/[^/ ]+/[^/ ]*/stable")
        for _ in range(4):
            self.tap(DOWN)
        on = self.capture("setting-on")
        if not re.search(r"GROUP SONG VERSIONS[^\n]*(?:ON|0N)", on):
            raise RuntimeError(f"Expected the grouping setting to be on: {on}")
        self.tap(A)
        self.until(lambda: "group_song_versions = false" in self.read_log(), "live setting change")
        off = self.capture("setting-off")
        if not re.search(r"GROUP SONG VERSIONS[^\n]*OFF", off):
            raise RuntimeError(f"Expected the grouping setting to be off: {off}")
        for _ in range(3):
            self.tap(B)
        self.screen(MENU)
        self.tap(A)
        self.screen(LIBRARY)
        self.find_song()
        self.exercise(grouped=False)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--dlc", type=Path, required=True,
                        help="source folder containing both Two Faced packages")
    parser.add_argument("--evidence", type=Path, required=True)
    parser.add_argument("--edition", choices=("retail", "ultimate"), default="ultimate")
    parser.add_argument("--backend", choices=("d3d12", "vulkan"), default="d3d12")
    parser.add_argument("--timeout", type=int, default=420)
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--ungrouped", action="store_true")
    mode.add_argument("--toggle-in-game", action="store_true")
    args = parser.parse_args()
    if os.name != "nt":
        parser.error("This runner requires Windows")
    args.evidence.mkdir(parents=True, exist_ok=False)
    scratch_root = ROOT / "out/_scratch"
    scratch_root.mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="song-versions-", dir=scratch_root) as temp:
        scratch = Path(temp)
        fixture = scratch / "dlc"
        fixture.mkdir()
        for name in PACKAGES:
            source = (args.dlc / name).resolve(strict=True)
            destination = fixture / name
            try:
                destination.hardlink_to(source)
            except OSError:
                shutil.copyfile(source, destination)
        run = Run(scratch, args.evidence.resolve())
        try:
            run.start(args.edition, args.backend, not args.ungrouped, fixture, args.timeout, args.toggle_in_game)
            run.enter_library()
            run.find_song()
            if args.toggle_in_game:
                run.toggle_in_game()
            else:
                run.exercise(not args.ungrouped)
            print(f"{args.edition} {args.backend}: song versions verified")
        finally:
            run.stop()


if __name__ == "__main__":
    main()
