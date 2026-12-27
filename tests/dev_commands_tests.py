"""Headless development command routing and settings-copy regressions."""
import importlib.util
import contextlib
import io
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import tomllib
import unittest
import zipfile
from types import SimpleNamespace
from unittest.mock import patch

SPEC = importlib.util.spec_from_file_location("dev_commands", Path(__file__).resolve().parents[1] / "scripts/dev/dev.py")
dev = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(dev)
REPOSITORY = Path(__file__).resolve().parents[1]
GIT_BASH = Path(os.environ.get("ProgramFiles", "C:/Program Files")) / "Git/bin/bash.exe"
BASH = str(GIT_BASH) if GIT_BASH.is_file() else shutil.which("bash")
PWSH = shutil.which("pwsh")
SHELL_ENV = dict(os.environ, NTFY_URL="")


class DevCommandsTests(unittest.TestCase):
    def setUp(self):
        self.scratch = tempfile.TemporaryDirectory(prefix="rb-blitz-dev-")
        self.addCleanup(self.scratch.cleanup)
        self.root = Path(self.scratch.name)
        self.root_patch = patch.object(dev, "ROOT", self.root)
        self.root_patch.start()
        self.addCleanup(self.root_patch.stop)
        self.env_patch = patch.dict(os.environ, {"XDG_CONFIG_HOME": str(self.root / "config")}, clear=True)
        self.env_patch.start()
        self.addCleanup(self.env_patch.stop)
        notifications = patch.object(dev, "notify_build")
        self.notify_build = notifications.start()
        self.addCleanup(notifications.stop)
        home = patch.object(Path, "home", return_value=self.root)
        home.start()
        self.addCleanup(home.stop)

    def test_native_architectures(self):
        for target in ("linux", "mac"):
            for machine, arch in (("AMD64", "amd64"), ("x86_64", "amd64"), ("aarch64", "arm64"), ("arm64", "arm64")):
                self.assertEqual(dev.preset(target, machine), f"{target}-{arch}-release")
        self.assertEqual(dev.preset("ios"), "ios-arm64-release")
        with self.assertRaises(ValueError):
            dev.preset("linux", "riscv64")

    def test_mobile_preserves_source_without_manual_orientation(self):
        source = self.root / "custom.toml"
        original = "# profile\n[launch]\ntarget = 'ultimate'\n"
        source.write_text(original)
        settings = source.with_name("custom.game-settings.toml")
        text = "schema_version = 1\n# retain this\n[graphics]\nforce_16_by_9 = false\naspect_ratio = 'auto'\nrenderer = 'vulkan'\n[provenance]\n'graphics.force_16_by_9' = 'automatic'\n[controller]\nscheme = 'xbox-series'\n"
        settings.write_text(text)
        copied = dev.mobile_profile(source)
        values = tomllib.loads(copied.with_name("settings.toml").read_text())
        self.assertNotIn("interface_orientation", values["graphics"])
        self.assertNotIn("gameplay_orientation", values["graphics"])
        self.assertEqual(values["graphics"]["aspect_ratio"], "auto")
        self.assertIs(values["graphics"]["force_16_by_9"], False)
        self.assertEqual(values["graphics"]["renderer"], "vulkan")
        self.assertEqual(values["provenance"]["graphics.force_16_by_9"], "automatic")
        self.assertEqual(values["controller"]["scheme"], "xbox-series")
        self.assertEqual(settings.read_text(), text)
        self.assertEqual(source.read_text(), original)
        self.assertEqual(copied.read_text(), original)
        self.assertIn("# retain this", copied.with_name("settings.toml").read_text())

    def test_rotation_preview_keeps_saved_orientation_in_isolated_copy(self):
        build = self.root / "out/build/mac-arm64-release"
        build.mkdir(parents=True)
        (build / "rb_blitz").touch()
        source = self.root / "custom.toml"
        source.write_text("[launch]\ntarget = 'common'\n")
        saved = source.with_name("custom.game-settings.toml")
        contents = "schema_version = 1\n[graphics]\norientation = 'landscape'\n"
        saved.write_text(contents)
        with patch.object(dev, "execute", return_value=0) as execute, \
                patch.object(dev, "preset", return_value="mac-arm64-release"):
            self.assertEqual(dev.run_game("mac", [
                "--mobile-rotation", f"--blitz.runtime.launcher_profile={source}"]), 0)
        command = execute.call_args.args[0]
        self.assertIn("--blitz.diagnostics.mobile_rotation_preview=true", command)
        self.assertIn("--blitz.diagnostics.mouse_as_touch=true", command)
        profile = next(arg.split("=", 1)[1] for arg in command if "launcher_profile=" in arg)
        self.assertEqual(Path(profile).with_name("settings.toml").read_text(), contents)
        self.assertEqual(saved.read_text(), contents)
        with self.assertRaises(ValueError):
            dev.run_game("linux", ["--mobile-rotation"])

    def test_profile_precedence(self):
        build = self.root / "build"
        build.mkdir()
        config = dev.native_config("linux")
        config.mkdir(parents=True)
        pointer = config / "settings_dir.txt"
        pointer.write_text(str(self.root / "chosen"))
        (build / "rb_blitz_launcher.portable").touch()
        self.assertEqual(dev.profile_path("linux", build), self.root / "chosen/launcher.toml")
        with patch.dict(os.environ, {"RBBLITZ_CONTROLLER_SETTINGS_PROFILE": "environment.toml"}):
            self.assertEqual(dev.profile_path("linux", build), build / "environment.toml")
            self.assertEqual(dev.profile_path("linux", build, "explicit.toml"), build / "explicit.toml")
        pointer.unlink()
        self.assertEqual(dev.profile_path("linux", build), build / "launcher.toml")

    def test_dlc_native_precedence_and_relative_legacy(self):
        profile = self.root / "launcher.toml"
        library = self.root / "music with spaces"
        library.mkdir()
        profile.write_text("[settings]\ndlc_root = 'music with spaces'\n")
        expected = [f"--blitz.runtime.dlc_root={library}"]
        self.assertEqual(dev.dlc_arguments("linux", self.root, profile, []), expected)
        self.assertEqual(dev.dlc_arguments("linux", self.root, profile, ["--dlc_root=empty"]), [])
        with patch.dict(os.environ, {"REX_BLITZ_RUNTIME_DLC_LIBRARY": "explicit"}):
            self.assertEqual(dev.dlc_arguments("linux", self.root, profile, []), [])
        config = dev.native_config("linux")
        config.mkdir(parents=True)
        (config / "paths.toml").write_text("schema_version = 1\n[paths]\ndlc_root = '/unavailable-drive'\n")
        self.assertEqual(dev.dlc_arguments("linux", self.root, profile, []), [])

    def test_desktop_run_preserves_arguments_and_avoids_ui(self):
        build = self.root / "out/build/linux-amd64-release"
        build.mkdir(parents=True)
        (build / "rb_blitz").touch()
        with patch.object(dev.platform, "machine", return_value="x86_64"), patch.object(dev, "execute", return_value=0) as run:
            dev.run_game("linux", ["--mobile", "--no-dlc", "--normal", "--log.file_name=path with spaces;$(echo nope)"])
        args, cwd = run.call_args.args
        self.assertEqual(cwd, build)
        self.assertIn("--ui.fullscreen=false", args)
        self.assertIn("--blitz.diagnostics.mouse_as_touch=true", args)
        self.assertIn("--blitz.diagnostics.mobile_preview=true", args)
        self.assertNotIn("--mobile", args)
        self.assertNotIn("--touch", args)
        self.assertIn("--blitz.compatibility.ultimate_mode=0", args)
        self.assertIn("--log.file_name=path with spaces;$(echo nope)", args)
        self.assertIn(f"--blitz.runtime.dlc_root={self.root / 'out/no-dlc'}", args)
        copied = Path(next(arg.split("=", 1)[1] for arg in args if arg.startswith("--blitz.runtime.launcher_profile=")))
        self.assertNotIn("interface_orientation", tomllib.loads(copied.with_name("settings.toml").read_text()).get("graphics", {}))

    def test_windowed_portrait_dimensions_are_forwarded(self):
        build = self.root / "out/build/linux-amd64-release"
        build.mkdir(parents=True)
        (build / "rb_blitz").touch()
        with patch.object(dev.platform, "machine", return_value="x86_64"), patch.object(dev, "execute", return_value=0) as run:
            dev.run_game("linux", ["--windowed", "--ui.window_width=480", "--ui.window_height=800"])
        args = run.call_args.args[0]
        self.assertIn("--ui.fullscreen=false", args)
        self.assertIn("--ui.window_width=480", args)
        self.assertIn("--ui.window_height=800", args)

    def test_touch_is_opt_in_and_explicit_engine_override_follows_default(self):
        for target in ("linux", "mac"):
            build = self.root / "out/build" / f"{target}-amd64-release"
            build.mkdir(parents=True)
            (build / "rb_blitz").touch()
            with patch.object(dev.platform, "machine", return_value="x86_64"), patch.object(Path, "home", return_value=self.root), patch.object(dev, "execute", return_value=0) as run:
                dev.run_game(target, [])
                self.assertFalse(any("mouse_as_touch" in arg for arg in run.call_args.args[0]))
                self.assertFalse(any("mobile_preview" in arg for arg in run.call_args.args[0]))
                override = "--blitz.diagnostics.mouse_as_touch=false"
                dev.run_game(target, ["--touch", override])
                args = run.call_args.args[0]
                self.assertLess(args.index("--blitz.diagnostics.mouse_as_touch=true"), args.index(override))
                self.assertNotIn("--touch", args)

    def test_build_failure_prevents_packaging(self):
        with patch.object(dev.platform, "system", return_value="Linux"), patch.object(dev, "build_game", return_value=17), patch.object(dev, "execute") as execute:
            self.assertEqual(dev.main(["linux", "build-installer", "--version", "1.0.0"]), 17)
            execute.assert_not_called()
            self.notify_build.assert_called_once_with("Linux package build", 17)

    def test_build_portable_uses_native_architecture_and_packager(self):
        with patch.object(dev.platform, "system", return_value="Linux"), \
                patch.object(dev.platform, "machine", return_value="aarch64"), \
                patch.object(dev, "build_game", return_value=0) as build, \
                patch.object(dev, "execute", return_value=0) as execute:
            self.assertEqual(dev.main(["linux", "build-portable", "--output", "out/with spaces"]), 0)
            build.assert_called_once_with("linux", ["--target", "rb_blitz", "rb_blitz_controller_schemes"])
            self.assertEqual(execute.call_args.args[0][2:], [
                "--build-dir", str(self.root / "out/build/linux-arm64-release"),
                "--portable", "arm64", "--output", "out/with spaces"])
            self.notify_build.assert_not_called()
            build.return_value = 17
            execute.reset_mock()
            self.assertEqual(dev.main(["linux", "build-portable"]), 17)
            execute.assert_not_called()
        with patch.object(dev.platform, "system", return_value="Darwin"), \
                patch.object(dev, "execute", return_value=0) as execute:
            self.assertEqual(dev.main(["mac", "build-portable"]), 0)
            execute.assert_called_once_with(["sh", str(self.root / "installer/macos/build.sh"), "--portable"])
            with self.assertRaisesRegex(ValueError, "Use build-ios"):
                dev.main(["ios", "build-portable"])

    def test_ios_uses_device_paths_and_never_host_game_directory(self):
        with patch.object(dev, "execute", return_value=0) as execute:
            dev.run_game("ios", ["--device", "device with spaces", "--normal", "--bundle-id", "test.app"])
        command = execute.call_args.args[0]
        self.assertEqual(command[:7], ["xcrun", "devicectl", "device", "process", "launch", "--device", "device with spaces"])
        self.assertIn("test.app", command)
        self.assertFalse(any("game_root" in arg or "launcher_profile" in arg for arg in command))
        with self.assertRaises(ValueError):
            dev.run_game("ios", [])

    def test_help_has_no_filesystem_or_process_effects(self):
        with patch.object(dev, "execute") as execute, contextlib.redirect_stdout(io.StringIO()):
            for target in ("linux", "mac", "ios"):
                self.assertEqual(dev.main([target, "run", "--help"]), 0)
            execute.assert_not_called()
        self.assertEqual(list(self.root.iterdir()), [])

    @unittest.skipUnless(BASH, "Bash is unavailable")
    def test_shell_detects_hosts_and_preserves_sourced_arguments(self):
        argument = '--log.file_name=space ; $(echo should-stay-literal)'
        script = '''
uname() { if [ "$1" = -s ]; then printf '%s' "$TEST_HOST"; else printf arm64; fi; }
source "$1"
printf '%s\\0' "$RBBLITZ_DEV_PLATFORM"
_rbblitz_dev() { printf '%s\\0' "$@"; }
run-game-mobile "$2"
'''
        for host, target in (("MINGW64_NT", "windows"), ("Linux", "linux"), ("Darwin", "mac")):
            env = dict(SHELL_ENV, TEST_HOST=host)
            env.pop("RBBLITZ_DEV_PLATFORM", None)
            result = subprocess.run([BASH, "-c", script, "dev-test", (REPOSITORY / "dev.sh").as_posix(), argument],
                                    env=env, capture_output=True, check=True)
            self.assertEqual(result.stdout.split(b"\0")[:-1], [target.encode(), b"run", b"--mobile", argument.encode()])

    @unittest.skipUnless(BASH, "Bash is unavailable")
    def test_ios_build_shortcut_loads_local_tools_and_preserves_arguments(self):
        scripts = self.root / "scripts"
        shutil.copytree(REPOSITORY / "scripts/dev", scripts / "dev")
        entry = self.root / "dev.sh"
        shutil.copy2(REPOSITORY / "dev.sh", entry)
        builder = scripts / "ios/build.sh"
        builder.parent.mkdir()
        builder.write_text("printf '%s\\0' \"$DEVELOPER_DIR\" \"${PATH%%:*}\" \"$@\"\nexit 23\n")
        (self.root / "dev.ios.local.sh").write_text(
            'export DEVELOPER_DIR="/Xcode with spaces"\n'
            'export PATH="$RBBLITZ_DEV_ROOT/local tools:$PATH"\n'
        )
        env = dict(SHELL_ENV, RBBLITZ_DEV_PLATFORM="mac", DEVELOPER_DIR="/Parent Xcode")
        args = ["--ultimate-source", "Archive with spaces.zip"]
        shell_root = subprocess.check_output([BASH, "-c", 'cd -- "$1" && pwd', "dev-test", str(self.root)],
                                             env=SHELL_ENV).strip()
        expected = [b"/Xcode with spaces", shell_root + b"/local tools", *map(os.fsencode, args)]
        for command in ([BASH, str(entry), "build-ios", *args],
                        [BASH, str(entry), "--platform", "ios", "build", *args]):
            result = subprocess.run(command, env=env, capture_output=True)
            self.assertEqual(result.returncode, 23, result.stderr)
            self.assertEqual(result.stdout.split(b"\0")[:-1], expected)
        result = subprocess.run(
            [BASH, "-c", 'source "$1"; shift; build-ios "$@"; printf "%s\\0" "$?" "$DEVELOPER_DIR"',
             "dev-test", str(entry), *args], env=env, capture_output=True, check=True)
        self.assertEqual(result.stdout.split(b"\0")[:-1], [*expected, b"23", b"/Parent Xcode"])

    @unittest.skipUnless(BASH, "Bash is unavailable")
    def test_shell_dispatch_propagates_exit_and_preserves_arguments(self):
        # Mock the platform executable; never launch a game or a build.
        script = '''
source "$1"
pwsh() { printf '%s\\0' "$@"; return 23; }
_rbblitz_dev run '--log.file_name=space ; $literal'
'''
        env = dict(SHELL_ENV, RBBLITZ_DEV_PLATFORM="windows")
        result = subprocess.run([BASH, "-c", script, "dev-test", (REPOSITORY / "dev.sh").as_posix()],
                                env=env, capture_output=True)
        self.assertEqual(result.returncode, 23)
        arguments = result.stdout.split(b"\0")[:-1]
        self.assertEqual(arguments[-2:], [b"run", b"--log.file_name=space ; $literal"])

    @unittest.skipUnless(BASH, "Bash is unavailable")
    def test_windows_target_build_shortcuts(self):
        script = '''
source "$1"
_rbblitz_dev() { printf '%s\\0' "$@"; }
build-pc --target rb_blitz
build-xbox -Mode Bundled -GameDir 'game with spaces'
build-android --abi x86_64 --sdk 'SDK with spaces'
'''
        env = dict(SHELL_ENV, RBBLITZ_DEV_PLATFORM="windows")
        result = subprocess.run([BASH, "-c", script, "dev-test", (REPOSITORY / "dev.sh").as_posix()],
                                env=env, capture_output=True, check=True)
        self.assertEqual(result.stdout.split(b"\0")[:-1], [
            b"build-pc", b"--target", b"rb_blitz",
            b"build-xbox", b"-Mode", b"Bundled", b"-GameDir", b"game with spaces",
            b"build-android", b"--abi", b"x86_64", b"--sdk", b"SDK with spaces"])

    def test_android_reconfigures_cached_sdk_paths(self):
        spec = importlib.util.spec_from_file_location("android_build", REPOSITORY / "scripts/android/build.py")
        android = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(android)
        host = self.root / "out/build/win-amd64-release"
        host.mkdir(parents=True)
        (host / "CMakeCache.txt").write_text("REXSDK_DIR:PATH=old-sdk\nRBBLITZ_USE_INSTALLED_SDK:BOOL=ON\n")
        target = self.root / "out/build/android-arm64-release"
        target.mkdir(parents=True)
        (target / "CMakeCache.txt").write_text("REXSDK_DIR:PATH=old-sdk\nRBBLITZ_USE_INSTALLED_SDK:BOOL=OFF\n")
        for build in (host, target):
            (build / "cmake_pch.hxx.pch").touch()
            (build / "existing-object.o").touch()
        ndk = self.root / "ndk"
        args = SimpleNamespace(abi="arm64-v8a", cmake_arg=["-DOTHER_SETTING=ON"])
        with patch.object(android, "ROOT", self.root), \
                patch.object(android, "host_configuration", return_value=("win-amd64", ".exe")), \
                patch.object(android, "require_file", side_effect=lambda path: path), \
                patch.object(android, "run") as run:
            android.configure_and_build(args, ndk)
        commands = [call.args for call in run.call_args_list]
        self.assertEqual(commands[0][-1], "--windows-compatible")
        sdk_options = (f"-DREXSDK_DIR={self.root / 'rexglue-sdk'}", "-DRBBLITZ_USE_INSTALLED_SDK=OFF")
        self.assertEqual(commands[1], ("cmake", "--preset", "win-amd64-release", *sdk_options))
        self.assertEqual(commands[2][:4], ("cmake", "--build", "--preset", "win-amd64-release"))
        self.assertEqual(commands[3][:5], ("cmake", "--preset", "android-arm64-release", *sdk_options))
        self.assertEqual(commands[3][-1], "-DOTHER_SETTING=ON")
        for build in (host, target):
            self.assertFalse((build / "cmake_pch.hxx.pch").exists())
            self.assertTrue((build / "existing-object.o").exists())

        for build in (host, target):
            (build / "CMakeCache.txt").write_text(
                f"REXSDK_DIR:PATH={(self.root / 'rexglue-sdk').as_posix()}\nRBBLITZ_USE_INSTALLED_SDK:BOOL=OFF\n")
            (build / "cmake_pch.hxx.pch").touch()
        with patch.object(android, "ROOT", self.root), \
                patch.object(android, "host_configuration", return_value=("win-amd64", ".exe")), \
                patch.object(android, "require_file", side_effect=lambda path: path), \
                patch.object(android, "run") as run:
            android.configure_and_build(args, ndk)
        self.assertEqual(run.call_args_list[1].args[:4], ("cmake", "--build", "--preset", "win-amd64-release"))
        for build in (host, target):
            self.assertTrue((build / "cmake_pch.hxx.pch").exists())

    @unittest.skipUnless(sys.platform == "win32", "Windows console handling")
    def test_android_build_runs_configured_ninja_directly(self):
        spec = importlib.util.spec_from_file_location("android_build", REPOSITORY / "scripts/android/build.py")
        android = importlib.util.module_from_spec(spec)
        spec.loader.exec_module(android)
        build = self.root / "out/build/android-arm64-release"
        build.mkdir(parents=True)
        ninja = self.root / "tools with spaces/ninja.exe"
        (build / "CMakeCache.txt").write_text(
            f"CMAKE_GENERATOR:INTERNAL=Ninja\nCMAKE_MAKE_PROGRAM:FILEPATH={ninja.as_posix()}\n")
        env = {"CMAKE_BUILD_PARALLEL_LEVEL": "4"}
        with patch.object(android, "run") as run:
            android.build_targets("android-arm64-release", build, "rb_blitz", "blitz_setup", env=env)
        run.assert_called_once_with(ninja.as_posix(), "-C", build, "-j", "4", "rb_blitz", "blitz_setup", env=env)

    @unittest.skipUnless(sys.platform == "win32" and PWSH, "PowerShell 7 on Windows is unavailable")
    def test_xbox_build_packages_and_deploys_only_after_success(self):
        scripts = self.root / "scripts/dev"
        scripts.mkdir(parents=True)
        builder = scripts / "build-xbox.ps1"
        shutil.copy2(REPOSITORY / "scripts/dev/build-xbox.ps1", builder)
        receipt = self.root / "notifications.txt"
        (scripts.parent / "send-ntfy.ps1").write_text('''
param($Title, $Message)
Add-Content -LiteralPath $env:TEST_NTFY_RECEIPT -Value $Title
''')
        (scripts / "dev-windows.ps1").write_text('''
$Global:RbBlitzRoot = (Resolve-Path "$PSScriptRoot/../..").Path
$Global:RbBlitzPreset = 'win-amd64-release'
if ($env:TEST_XBOX_BUSY -eq '1') {
    $lockPath = Join-Path $Global:RbBlitzRoot 'out/build/xbox-uwp-amd64-release.lock'
    $script:heldBuildLock = [IO.File]::Open($lockPath, 'Open', 'ReadWrite', 'None')
    $script:activeBuild = $true
}
function Get-BuildTreeUser {
    param($Preset, $BuildDir)
    if ($script:activeBuild) { [pscustomobject]@{ Name = 'cmake.exe'; ProcessId = 123 } }
}
function Start-Sleep {
    param($Seconds)
    if ($script:heldBuildLock) {
        $script:heldBuildLock.Dispose()
        $script:heldBuildLock = $null
    } elseif ($script:activeBuild) {
        $script:activeBuild = $false
    } else {
        throw 'Unexpected wait after both build owners released the tree.'
    }
}
function Build-Blitz {
    [CmdletBinding()]
    param([Parameter(ValueFromRemainingArguments=$true)][string[]]$Extra)
    Write-Output ('host: ' + ($Extra -join ' '))
}
function cmd.exe {
    Write-Output ('store: ' + ($args -join ' '))
    $global:LASTEXITCODE = [int]$env:TEST_STORE_EXIT
}
''')
        packager = self.root / "installer/xbox/package.ps1"
        packager.parent.mkdir(parents=True)
        packager.write_text('''
param($Mode, $SdkVersion, $GameDir, $DevelopmentConsole, $Result)
if ($env:TEST_PACKAGE_FAIL -eq '1') { throw 'Signing failed.' }
$Result.Version = '1.0.21.0'
$Result.Path = "out/xbox-dev-mode/RBBlitz.DevMode$Mode.x64.appx"
Write-Output "package: $Mode $SdkVersion $GameDir"
if ($DevelopmentConsole) { Write-Output "development version for: $DevelopmentConsole" }
''')
        (packager.parent / "deploy-portal.ps1").write_text('''
param($Mode, $ConsoleIp)
Write-Output "deploy: $Mode $ConsoleIp"
''')
        vs = self.root / "Visual Studio"
        vcvars = vs / "VC/Auxiliary/Build/vcvarsall.bat"
        vcvars.parent.mkdir(parents=True)
        vcvars.touch()
        env = dict(SHELL_ENV, VSINSTALLDIR=str(vs), TEST_STORE_EXIT="0", TEST_XBOX_BUSY="0",
                   TEST_NTFY_RECEIPT=str(receipt))
        command = [PWSH, "-NoProfile", "-File", str(builder)]
        success = subprocess.run(command, env=env, text=True, capture_output=True)
        self.assertEqual(success.returncode, 0, success.stderr)
        lines = success.stdout.splitlines()
        self.assertEqual(lines[0], "host: --target rexglue rb_blitz_fingerprint rb_blitz_toolchain rb_blitz_controller_schemes rb_blitz_native_embed_config")
        self.assertIn("x64 store 10.0.26100.0 && cmake --preset xbox-uwp-amd64-release && cmake --build --preset xbox-uwp-amd64-release --target rb_blitz", lines[1])
        self.assertEqual(lines[2].strip(), "package: Importer 10.0.26100.0")
        self.assertEqual(lines[3:], ["development version for: xbox", "deploy: Importer xbox"])
        self.assertEqual(receipt.read_text().splitlines(), ["Xbox build completed"])
        bundled = [*command, "-Mode", "Bundled", "-GameDir", "game with spaces"]
        success = subprocess.run(bundled, env=env, text=True, capture_output=True)
        self.assertEqual(success.returncode, 0, success.stderr)
        self.assertIn("package: Bundled 10.0.26100.0 game with spaces", success.stdout)
        self.assertIn("deploy: Bundled xbox", success.stdout)
        local = subprocess.run([*command, "-NoDeploy"], env=env, text=True, capture_output=True)
        self.assertEqual(local.returncode, 0, local.stderr)
        self.assertIn("package: Importer", local.stdout)
        self.assertNotIn("development version for:", local.stdout)
        self.assertNotIn("deploy:", local.stdout)
        receipt.unlink()
        deploy_only = subprocess.run([*command, "-DeployOnly", "-ConsoleIp", "test-console"],
                                     env=dict(env, VSINSTALLDIR="missing"), text=True, capture_output=True)
        self.assertEqual(deploy_only.returncode, 0, deploy_only.stderr)
        self.assertEqual(deploy_only.stdout.splitlines(), ["deploy: Importer test-console"])
        self.assertFalse(receipt.exists())
        failed = subprocess.run(bundled, env=dict(env, TEST_STORE_EXIT="17"), text=True, capture_output=True)
        self.assertNotEqual(failed.returncode, 0)
        self.assertNotIn("package:", failed.stdout)
        self.assertNotIn("deploy:", failed.stdout)
        self.assertEqual(receipt.read_text().splitlines(), ["Xbox build failed"])
        failed = subprocess.run(command, env=dict(env, TEST_PACKAGE_FAIL="1"), text=True, capture_output=True)
        self.assertNotEqual(failed.returncode, 0)
        self.assertNotIn("deploy:", failed.stdout)
        self.assertEqual(receipt.read_text().splitlines(), ["Xbox build failed", "Xbox build failed"])
        queued = subprocess.run(command, env=dict(env, TEST_XBOX_BUSY="1"), text=True, capture_output=True, timeout=30)
        self.assertEqual(queued.returncode, 0, queued.stderr)
        lines = queued.stdout.splitlines()
        self.assertIn("Waiting for another build-xbox invocation", lines[0])
        self.assertIn("Waiting for cmake.exe (pid 123)", lines[1])
        self.assertTrue(lines[2].startswith("host: "), queued.stdout)
        self.assertEqual(lines[-1], "deploy: Importer xbox")

    @unittest.skipUnless(sys.platform == "win32" and PWSH, "PowerShell 7 on Windows is unavailable")
    def test_xbox_deployment_reports_only_the_verified_version(self):
        installer = self.root / "installer/xbox"
        installer.mkdir(parents=True)
        deploy = installer / "deploy-portal.ps1"
        shutil.copy2(REPOSITORY / "installer/xbox/deploy-portal.ps1", deploy)
        (installer / "device-portal.ps1").write_text('''
function Get-XboxPackageManifest {
    [xml]'<Package><Identity Name="RBBlitz.DevModeImporter" Version="1.0.21.0" ProcessorArchitecture="x64" /></Package>'
}
function Invoke-DevicePortal {
    param([int]$Timeout, [string[]]$Arguments)
    if ($Arguments[-1].EndsWith('/os/info')) { 'Set-Cookie: CSRF-Token=mock;' }
    if ($Arguments[-1].EndsWith('/state')) { '{"Success": true}' }
}
function Get-XboxInstalledPackages {
    [pscustomobject]@{ PackageFullName = "RBBlitz.DevModeImporter_$($env:TEST_XBOX_VERSION)_x64__mock" }
}
''')
        packages = self.root / "out/xbox-dev-mode"
        packages.mkdir(parents=True)
        (packages / "RBBlitz.DevModeImporter.x64.appx").touch()
        scripts = self.root / "scripts"
        scripts.mkdir()
        receipt = self.root / "deploy-notification.txt"
        (scripts / "send-ntfy.ps1").write_text('''
param($Title, $Message)
Set-Content -LiteralPath $env:TEST_NTFY_RECEIPT -Value @($Title, $Message)
''')
        command = [PWSH, "-NoProfile", "-File", str(deploy)]
        env = dict(SHELL_ENV, TEST_NTFY_RECEIPT=str(receipt))
        failed = subprocess.run(command, env=dict(env, TEST_XBOX_VERSION="1.0.20.0"),
                                text=True, capture_output=True)
        self.assertNotEqual(failed.returncode, 0)
        self.assertIn("did not list", failed.stderr)
        self.assertEqual(receipt.read_text().splitlines()[0], "Xbox deployment failed")
        verified = subprocess.run(command, env=dict(env, TEST_XBOX_VERSION="1.0.21.0"),
                                  text=True, capture_output=True)
        self.assertEqual(verified.returncode, 0, verified.stderr)
        self.assertEqual(receipt.read_text().splitlines(), [
            "Xbox deployment verified", "Verified Rock Band Blitz version 1.0.21.0 on Xbox."])

    @unittest.skipUnless(sys.platform == "win32" and PWSH, "PowerShell 7 on Windows is unavailable")
    def test_xbox_development_version_uses_matching_installed_and_cached_packages(self):
        package = self.root / "cached.appx"
        with zipfile.ZipFile(package, "w") as archive:
            archive.writestr("AppxManifest.xml", '<Package><Identity Version="1.0.18.0" /></Package>')
        probe = self.root / "version.ps1"
        probe.write_text('''
param($Helpers, $Previous)
$ErrorActionPreference = 'Stop'
. $Helpers
function curl.exe {
    $global:LASTEXITCODE = 0
    @'
{"InstalledPackages":[
  {"PackageFullName":"RBBlitz.DevModeImporter_1.0.21.0_x64__mock","Publisher":"CN=RB Blitz Dev Mode Importer"},
  {"PackageFullName":"RBBlitz.DevModeImporter_1.0.99.0_x64__other","Publisher":"CN=Another Publisher"},
  {"PackageFullName":"RBBlitz.DevModeBundled_1.0.23.0_x64__mock","Publisher":"CN=RB Blitz Dev Mode Bundled"}
]}
'@
}
$identity = @{ Name = 'RBBlitz.DevModeImporter'; Publisher = 'CN=RB Blitz Dev Mode Importer'; Version = '1.0.17.0' }
(Get-XboxDevelopmentVersion 'test-console' $identity $Previous).ToString()
function curl.exe { $global:LASTEXITCODE = 7 }
$WarningPreference = 'SilentlyContinue'
(Get-XboxDevelopmentVersion 'test-console' $identity $Previous).ToString()
''')
        helpers = REPOSITORY / "installer/xbox/device-portal.ps1"
        result = subprocess.run([PWSH, "-NoProfile", "-File", str(probe), str(helpers), str(package)],
                                env=SHELL_ENV, text=True, capture_output=True)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertEqual(result.stdout.splitlines(), ["1.0.22.0", "1.0.19.0"])


if __name__ == "__main__":
    unittest.main()
