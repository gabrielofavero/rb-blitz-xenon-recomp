"""Run a Windows acceptance process on a desktop that never receives user focus."""

import argparse
import ctypes as ct
from ctypes import wintypes as wt
import json
import os
from pathlib import Path
import subprocess
import time
import uuid


class StartupInfo(ct.Structure):
    _fields_ = [
        ("cb", wt.DWORD), ("reserved", wt.LPWSTR), ("desktop", wt.LPWSTR),
        ("title", wt.LPWSTR), ("x", wt.DWORD), ("y", wt.DWORD),
        ("width", wt.DWORD), ("height", wt.DWORD), ("columns", wt.DWORD),
        ("rows", wt.DWORD), ("fill", wt.DWORD), ("flags", wt.DWORD),
        ("show", wt.WORD), ("reserved_size", wt.WORD), ("reserved_data", ct.c_void_p),
        ("stdin", wt.HANDLE), ("stdout", wt.HANDLE), ("stderr", wt.HANDLE),
    ]


class ProcessInfo(ct.Structure):
    _fields_ = [("process", wt.HANDLE), ("thread", wt.HANDLE),
                ("pid", wt.DWORD), ("thread_id", wt.DWORD)]


class BasicJobLimits(ct.Structure):
    _fields_ = [
        ("process_time", ct.c_int64), ("job_time", ct.c_int64), ("flags", wt.DWORD),
        ("minimum_working_set", ct.c_size_t), ("maximum_working_set", ct.c_size_t),
        ("process_limit", wt.DWORD), ("affinity", ct.c_size_t),
        ("priority", wt.DWORD), ("scheduling", wt.DWORD),
    ]


class ExtendedJobLimits(ct.Structure):
    _fields_ = [("basic", BasicJobLimits), ("io_counters", ct.c_uint64 * 6),
                ("process_memory", ct.c_size_t), ("job_memory", ct.c_size_t),
                ("peak_process_memory", ct.c_size_t), ("peak_job_memory", ct.c_size_t)]


def function(dll, name, result, *arguments):
    entry = getattr(dll, name)
    entry.restype = result
    entry.argtypes = arguments
    return entry


def checked(value):
    if not value:
        raise ct.WinError(ct.get_last_error())
    return value


def run(command, control, working_directory, timeout):
    kernel = ct.WinDLL("kernel32", use_last_error=True)
    user = ct.WinDLL("user32", use_last_error=True)
    window_callback = ct.WINFUNCTYPE(wt.BOOL, wt.HWND, wt.LPARAM)
    create_desktop = function(user, "CreateDesktopW", wt.HANDLE, wt.LPCWSTR,
                              wt.LPCWSTR, ct.c_void_p, wt.DWORD, wt.DWORD, ct.c_void_p)
    close_desktop = function(user, "CloseDesktop", wt.BOOL, wt.HANDLE)
    enum_windows = function(user, "EnumDesktopWindows", wt.BOOL, wt.HANDLE,
                            window_callback, wt.LPARAM)
    open_input = function(user, "OpenInputDesktop", wt.HANDLE, wt.DWORD, wt.BOOL, wt.DWORD)
    object_info = function(user, "GetUserObjectInformationW", wt.BOOL, wt.HANDLE,
                           ct.c_int, ct.c_void_p, wt.DWORD, ct.c_void_p)
    window_pid = function(user, "GetWindowThreadProcessId", wt.DWORD, wt.HWND, ct.POINTER(wt.DWORD))
    post_message = function(user, "PostMessageW", wt.BOOL, wt.HWND, wt.UINT, wt.WPARAM, wt.LPARAM)
    create_job = function(kernel, "CreateJobObjectW", wt.HANDLE, ct.c_void_p, wt.LPCWSTR)
    set_job = function(kernel, "SetInformationJobObject", wt.BOOL, wt.HANDLE, ct.c_int,
                       ct.c_void_p, wt.DWORD)
    assign_job = function(kernel, "AssignProcessToJobObject", wt.BOOL, wt.HANDLE, wt.HANDLE)
    close_handle = function(kernel, "CloseHandle", wt.BOOL, wt.HANDLE)
    create_process = function(kernel, "CreateProcessW", wt.BOOL, wt.LPCWSTR, wt.LPWSTR,
                              ct.c_void_p, ct.c_void_p, wt.BOOL, wt.DWORD, ct.c_void_p,
                              wt.LPCWSTR, ct.POINTER(StartupInfo), ct.POINTER(ProcessInfo))
    resume = function(kernel, "ResumeThread", wt.DWORD, wt.HANDLE)
    terminate = function(kernel, "TerminateProcess", wt.BOOL, wt.HANDLE, wt.UINT)
    wait = function(kernel, "WaitForSingleObject", wt.DWORD, wt.HANDLE, wt.DWORD)
    exit_code = function(kernel, "GetExitCodeProcess", wt.BOOL, wt.HANDLE, ct.POINTER(wt.DWORD))

    def active_desktop_name():
        active = checked(open_input(0, False, 0x0001))  # DESKTOP_READOBJECTS
        try:
            name = ct.create_unicode_buffer(256)
            checked(object_info(active, 2, name, ct.sizeof(name), None))  # UOI_NAME
            return name.value
        finally:
            close_desktop(active)

    def write_receipt():
        temp = control / "background.tmp"
        temp.write_text(json.dumps(receipt, indent=2) + "\n", encoding="utf-8")
        temp.replace(control / "background.json")

    name = f"RbBlitzTest-{uuid.uuid4().hex[:12]}"
    active_before = active_desktop_name()
    desktop = checked(create_desktop(name, None, None, 0, 0x0001 | 0x0002, None))
    job = None
    info = ProcessInfo()
    receipt = {"desktop": name, "input_desktop_before": active_before}
    try:
        job = checked(create_job(None, None))
        limits = ExtendedJobLimits()
        limits.basic.flags = 0x2000 | 0x0020  # KILL_ON_JOB_CLOSE and PRIORITY_CLASS
        limits.basic.priority = 0x4000  # BELOW_NORMAL_PRIORITY_CLASS
        checked(set_job(job, 9, ct.byref(limits), ct.sizeof(limits)))
        startup = StartupInfo()
        startup.cb = ct.sizeof(startup)
        startup.desktop = name
        executable = str(Path(command[0]).resolve(strict=True))
        arguments = ct.create_unicode_buffer(subprocess.list2cmdline([executable, *command[1:]]))
        checked(create_process(executable, arguments, None, None, False,
                               0x00000004 | 0x08000000, None, str(working_directory),
                               ct.byref(startup), ct.byref(info)))  # CREATE_SUSPENDED | CREATE_NO_WINDOW
        if not assign_job(job, info.process):
            error = ct.get_last_error()
            terminate(info.process, 1)
            raise ct.WinError(error)
        if resume(info.thread) == 0xFFFFFFFF:
            raise ct.WinError(ct.get_last_error())
        receipt.update(pid=info.pid, input_desktop_after_launch=active_desktop_name())
        if receipt["input_desktop_after_launch"] == name:
            raise RuntimeError("The test desktop unexpectedly became the input desktop")
        write_receipt()

        @window_callback
        def request_close(window, _):
            pid = wt.DWORD()
            window_pid(window, ct.byref(pid))
            if pid.value == info.pid:
                post_message(window, 0x0010, 0, 0)  # WM_CLOSE
            return True

        deadline = time.monotonic() + timeout
        while (state := wait(info.process, 125)) == 258:  # WAIT_TIMEOUT
            if (control / "stop").exists() or time.monotonic() >= deadline:
                stopped = (control / "stop").exists()
                enum_windows(desktop, request_close, 0)
                if wait(info.process, 5000) != 0:  # WAIT_OBJECT_0
                    receipt["result"] = "forced-stop" if stopped else "timeout"
                    return 2
                receipt["result"] = "requested-stop" if stopped else "timeout"
                break
        else:
            if state != 0:
                raise ct.WinError(ct.get_last_error())
            receipt["result"] = "exited"
        result = wt.DWORD()
        checked(exit_code(info.process, ct.byref(result)))
        receipt["exit_code"] = result.value
        return 2 if receipt["result"] == "timeout" else result.value
    finally:
        if job:
            close_handle(job)
        if info.thread:
            close_handle(info.thread)
        if info.process:
            wait(info.process, 5000)
            close_handle(info.process)
        close_desktop(desktop)
        write_receipt()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--control-dir", type=Path, required=True,
                        help="new directory for the receipt and an optional stop file")
    parser.add_argument("--working-directory", type=Path, required=True)
    parser.add_argument("--timeout", type=float, default=600)
    parser.add_argument("command", nargs=argparse.REMAINDER)
    args = parser.parse_args()
    command = args.command[1:] if args.command[:1] == ["--"] else args.command
    if os.name != "nt" or not command or args.timeout <= 0:
        parser.error("a Windows command and a positive timeout are required")
    control = args.control_dir.resolve()
    control.mkdir(parents=True, exist_ok=False)
    return run(command, control, args.working_directory.resolve(strict=True), args.timeout)


if __name__ == "__main__":
    raise SystemExit(main())
