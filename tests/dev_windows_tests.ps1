# Headless Windows development helpers: no game process or input automation.
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '../scripts/dev/dev-windows.ps1')
$repository = $Global:RbBlitzRoot
$scratch = Join-Path $repository ('out/dev-command-tests/' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $scratch | Out-Null
$originalLocal = $env:LOCALAPPDATA
$originalAppData = $env:APPDATA
$originalProfile = $env:RBBLITZ_CONTROLLER_SETTINGS_PROFILE
$originalNtfy = $env:NTFY_URL
$dlcEnvironment = @{}
foreach ($name in @('REX_DLC_ROOT', 'REX_DLC_LIBRARY', 'REX_BLITZ_RUNTIME_DLC_ROOT', 'REX_BLITZ_RUNTIME_DLC_LIBRARY',
                    'ANDROID_HOME', 'ANDROID_SDK_ROOT', 'ANDROID_NDK_HOME', 'GRADLE_HOME')) {
    $dlcEnvironment[$name] = [Environment]::GetEnvironmentVariable($name)
    [Environment]::SetEnvironmentVariable($name, $null)
}
try {
    $env:NTFY_URL = 'http://127.0.0.1/test-builds'
    $notifications = [System.Collections.Generic.List[string]]::new()
    function Invoke-RestMethod {
        param($Uri, $Method, $ContentType, $Body, $TimeoutSec, $MaximumRedirection, $ErrorAction)
        $payload = [Text.Encoding]::UTF8.GetString($Body) | ConvertFrom-Json
        if ($Uri -ne 'http://127.0.0.1' -or $Method -ne 'Post' -or $payload.topic -ne 'test-builds') {
            throw 'Unexpected notification destination or payload.'
        }
        $notifications.Add($payload.title)
    }
    $Global:RbBlitzRoot = $scratch
    function Get-CimInstance {
        param($ClassName, $Filter, $ErrorAction)
        [pscustomobject]@{ ProcessId = 100; CommandLine = 'ninja.exe -C C:\\unrelated' }
        [pscustomobject]@{ ProcessId = 101; CommandLine = "ninja.exe -C `"$scratch\xbox tree`"" }
    }
    $owner = Get-BuildTreeUser -Preset 'xbox-uwp-amd64-release' -BuildDir (Join-Path $scratch 'xbox tree')
    if ($owner.ProcessId -ne 101) { throw 'A Ninja build with a native Windows path was missed.' }
    $env:LOCALAPPDATA = $scratch
    $env:APPDATA = $scratch
    $env:RBBLITZ_CONTROLLER_SETTINGS_PROFILE = $null
    $install = Join-Path $scratch 'Programs/Rock Band Blitz'
    $library = Join-Path $install 'music with spaces'
    New-Item -ItemType Directory -Force -Path $library | Out-Null
    # Isolate registry discovery from whichever versions are installed on the host.
    function Get-ItemProperty { param($LiteralPath, $ErrorAction) return $null }
    [IO.File]::WriteAllText((Join-Path $install 'paths.toml'), "schema_version = 1`n[paths]`ndlc_root = 'music with spaces'`n")
    $result = @(Get-BlitzDlcArguments)
    if ($result.Count -ne 1 -or $result[0] -ne "--dlc_root=$library") { throw 'Installed relative DLC root was not inherited.' }
    foreach ($flag in @('--dlc_root=empty', '--blitz.runtime.dlc_library=empty')) {
        if (@(Get-BlitzDlcArguments -Extra $flag).Count) { throw "Explicit override was ignored: $flag" }
    }
    $env:REX_BLITZ_RUNTIME_DLC_ROOT = 'explicit'
    if (@(Get-BlitzDlcArguments).Count) { throw 'Canonical environment override was ignored.' }
    $env:REX_BLITZ_RUNTIME_DLC_ROOT = $null
    $build = Join-Path $scratch ('out/build/' + $Global:RbBlitzPreset)
    New-Item -ItemType Directory -Force -Path $build | Out-Null
    [IO.File]::WriteAllText((Join-Path $build 'paths.toml'), "schema_version = 1`n[paths]`ndlc_root = '$library'`n")
    if (@(Get-BlitzDlcArguments).Count) { throw 'Checkout DLC precedence was lost.' }

    $profile = Join-Path $scratch 'custom.toml'
    $profileText = "schema_version = 1`n[launch]`ntarget = 'ultimate'`n"
    $settings = Join-Path $scratch 'custom.game-settings.toml'
    $settingsText = "schema_version = 1`n# retain this comment`n[graphics]`naspect_ratio = 'auto'`nforce_16_by_9 = false`nrenderer = 'vulkan'`n[controller]`nscheme = 'xbox-series'`n"
    [IO.File]::WriteAllText($profile, $profileText)
    [IO.File]::WriteAllText($settings, $settingsText)
    $prepared = @(New-BlitzMobileArguments -Extra "--blitz.runtime.launcher_profile=$profile", '--log.file_name=space ; $literal')
    if ($prepared.Count -ne 2 -or $prepared[1] -ne '--log.file_name=space ; $literal') { throw 'Portrait argument forwarding changed.' }
    $copy = $prepared[0].Substring('--launcher_profile='.Length)
    $verify = @'
import pathlib, sys, tomllib
file = pathlib.Path(sys.argv[1])
doc = tomllib.loads(file.with_name('settings.toml').read_text())
assert 'interface_orientation' not in doc['graphics']
assert 'gameplay_orientation' not in doc['graphics']
assert doc['graphics']['aspect_ratio'] == 'auto'
assert doc['graphics']['force_16_by_9'] is False
assert doc['graphics']['renderer'] == 'vulkan'
assert doc['controller']['scheme'] == 'xbox-series'
assert '# retain this comment' in file.with_name('settings.toml').read_text()
'@
    & python -c $verify $copy
    if ($LASTEXITCODE -ne 0) { throw 'Portrait TOML verification failed.' }
    if ([IO.File]::ReadAllText($profile) -cne $profileText -or [IO.File]::ReadAllText($settings) -cne $settingsText) {
        throw 'Portrait setup modified the source settings.'
    }
    # Resolve the normal launch command to a recorder instead of a native process.
    $gameExe = Join-Path $build 'rb_blitz.exe'
    New-Item -ItemType File -Path $gameExe | Out-Null
    function Capture-BlitzLaunch { $script:launchArgs = @($args) }
    Set-Alias -Name $gameExe -Value Capture-BlitzLaunch
    foreach ($dlcArgs in @(@('--dlc-dir', $library), @("--dlc-dir=$library"))) {
        run-game '--borderless' @dlcArgs
        if ("--blitz.runtime.dlc_root=$library" -notin $script:launchArgs -or
            '--ui.fullscreen=true' -notin $script:launchArgs -or
            '--ui.fullscreen_exclusive=false' -notin $script:launchArgs -or
            @($script:launchArgs | Where-Object { $_ -like '--dlc-dir*' -or $_ -eq '--borderless' }).Count) {
            throw 'Borderless launch or the DLC directory with spaces was not translated.'
        }
    }
    try {
        run-game '--dlc-dir' '--borderless'
        throw 'A missing DLC directory argument was accepted.'
    } catch {
        if ($_.Exception.Message -ne '--dlc-dir requires a DLC directory.') { throw }
    }
    # Exercise the quick launch separately, including its argument quoting.
    function Start-BlitzQuick { $script:launchArgs = @($args) }
    Run-Blitz '--quick' '--windowed' '--ui.window_width=480' '--ui.window_height=800'
    if ('--fullscreen=false' -notin $script:launchArgs -or
        '--ui.window_width=480' -notin $script:launchArgs -or '--ui.window_height=800' -notin $script:launchArgs) {
        throw 'Explicit portrait window dimensions were not forwarded.'
    }
    Run-Blitz '--quick' '--mobile' "--launcher_profile=$profile" '--blitz.diagnostics.mouse_as_touch=false'
    if ('--blitz.diagnostics.mobile_preview=true' -notin $script:launchArgs -or '--mobile' -in $script:launchArgs) {
        throw 'Mobile launch tag did not enable the mobile settings policy.'
    }
    $touchDefault = [Array]::IndexOf($script:launchArgs, '--blitz.diagnostics.mouse_as_touch=true')
    $touchOverride = [Array]::IndexOf($script:launchArgs, '--blitz.diagnostics.mouse_as_touch=false')
    if ($touchDefault -lt 0 -or $touchOverride -le $touchDefault -or '--touch' -in $script:launchArgs) {
        throw 'Touch launch tag was not translated before explicit overrides.'
    }
    Run-Blitz '--quick'
    if (@($script:launchArgs | Where-Object { $_ -like '*mouse_as_touch*' }).Count) {
        throw 'Ordinary launches enabled touch emulation.'
    }

    function Get-Process { param($Name, $ErrorAction) }
    $script:mockBuildExit = 0
    function cmake {
        $global:LASTEXITCODE = if ('--build' -in $args) { $script:mockBuildExit } else { 0 }
    }
    Build-Blitz
    $script:mockBuildExit = 17
    try {
        Build-Blitz -ErrorAction Stop
        throw 'A failed build returned successfully.'
    } catch {
        if ($_.Exception.Message -notlike '*cmake --build exited 17*') { throw }
    }
    if (($notifications -join ',') -ne 'Windows build completed,Windows build failed') {
        throw "Unexpected native build notifications: $($notifications -join ', ')"
    }
    $notifications.Clear()

    function Build-Blitz { $script:builtPortable = $true }
    build-pc
    if (-not $script:builtPortable -or (Get-Alias build-pc).Definition -ne 'Build-Blitz') {
        throw 'PC build did not use the native build command.'
    }
    $script:builtPortable = $false
    function python {
        if (-not $script:builtPortable) { throw 'Packaging ran before the game build.' }
        $script:portableArgs = @($args)
        $global:LASTEXITCODE = 0
    }
    $dist = Join-Path $scratch 'portable archives'
    build-portable --output $dist
    if ($script:portableArgs[0] -ne (Join-Path $scratch 'installer/tools/portable_zip.py') -or
        $script:portableArgs[2] -ne $build -or
        $script:portableArgs[4] -ne $Global:RbBlitzPreset.Split('-')[1] -or
        $script:portableArgs[6] -ne $dist) {
        throw 'Portable packaging lost the build, architecture, or output path.'
    }
    if (($notifications -join ',') -ne 'Windows portable build completed') {
        throw "Unexpected portable build notifications: $($notifications -join ', ')"
    }
    function python { $script:androidArgs = @($args); $global:LASTEXITCODE = 0 }
    build-android
    $expected = @((Join-Path $scratch 'scripts/android/build.py'),
        '--sdk', (Join-Path $scratch 'Android/Sdk'),
        '--ndk', (Join-Path $scratch 'out/android/toolchains/android-ndk-r29'),
        '--gradle', (Join-Path $scratch 'out/android/toolchains/gradle-8.13/bin/gradle.bat'))
    if (($script:androidArgs -join "`n") -cne ($expected -join "`n")) { throw 'Android default tool discovery changed.' }
    $env:ANDROID_HOME = Join-Path $scratch 'custom SDK'
    $env:ANDROID_NDK_HOME = Join-Path $scratch 'custom NDK'
    $env:GRADLE_HOME = Join-Path $scratch 'custom Gradle'
    build-android
    $expected = @((Join-Path $scratch 'scripts/android/build.py'), '--sdk', $env:ANDROID_HOME,
        '--ndk', $env:ANDROID_NDK_HOME, '--gradle', (Join-Path $env:GRADLE_HOME 'bin/gradle.bat'))
    if (($script:androidArgs -join "`n") -cne ($expected -join "`n")) { throw 'Android environment tool paths were ignored.' }
    build-android --abi x86_64 --sdk 'explicit SDK' '--ndk=explicit NDK' --gradle 'explicit Gradle'
    $expected = @((Join-Path $scratch 'scripts/android/build.py'), '--abi', 'x86_64',
        '--sdk', 'explicit SDK', '--ndk=explicit NDK', '--gradle', 'explicit Gradle')
    if (($script:androidArgs -join "`n") -cne ($expected -join "`n")) { throw 'Android explicit options were changed.' }
    build-android --help
    if ($script:androidArgs.Count -ne 2 -or $script:androidArgs[1] -ne '--help') { throw 'Android help received build options.' }

    function pwsh { $script:xboxArgs = @($args); $global:LASTEXITCODE = 0 }
    build-xbox -Mode Bundled -GameDir 'private game'
    $expected = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File',
        (Join-Path $scratch 'scripts/dev/build-xbox.ps1'), '-Mode', 'Bundled', '-GameDir', 'private game')
    if (($script:xboxArgs -join "`n") -cne ($expected -join "`n")) { throw 'Xbox package options were changed.' }
    build-xbox --help
    if ($script:xboxArgs[-1] -ne '-Help') { throw 'Xbox help was not forwarded.' }
    Write-Output 'PASS: DLC precedence, preview arguments, touch overrides, and target build dispatch.'
} finally {
    $Global:RbBlitzRoot = $repository
    $env:LOCALAPPDATA = $originalLocal
    $env:APPDATA = $originalAppData
    $env:RBBLITZ_CONTROLLER_SETTINGS_PROFILE = $originalProfile
    $env:NTFY_URL = $originalNtfy
    foreach ($name in $dlcEnvironment.Keys) { [Environment]::SetEnvironmentVariable($name, $dlcEnvironment[$name]) }
    $resolvedScratch = [IO.Path]::GetFullPath($scratch)
    $scratchParent = [IO.Path]::GetFullPath((Join-Path $repository 'out/dev-command-tests'))
    if ([IO.Path]::GetDirectoryName($resolvedScratch) -eq $scratchParent) {
        Remove-Item -LiteralPath $resolvedScratch -Recurse -Force
    }
}
