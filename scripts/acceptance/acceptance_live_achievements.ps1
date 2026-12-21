# Windows opt-in cases. Prepare a disposable profile and position its game window as
# described in live_achievements_coverage.json. This script attaches to that PID.
param(
    [ValidateSet('List', 'Alerts', 'Size', 'UltimateUnlockAll', 'RetailPowerups', 'OnlineGrant', 'OnlineReload', 'Currency', 'CurrencyCost', 'LibraryMusic', 'MusicPlayer', 'MusicNavigation', 'NotePrecision', 'CameraAngle', 'GameSpeed', 'TrackWiggles', 'Gems', 'DisablePlots', 'ForcePlot', 'ForceSkybox', 'AntiAliasing', 'NativeMsaa', 'TextureFiltering', 'DepthOfField', 'Force16By9', 'WindowOrientation', 'DynamicResolution', 'DynamicResolutionFloor', 'PerformanceOverlay', 'ControllerFaceOrder')]
    [string]$Case = 'List',
    [int]$ProcessId,
    [string]$ProfileRoot,
    [string]$LogPath,
    [string]$OutDir,
    [ValidateSet('D3D12', 'Vulkan')][string]$Backend,
    [ValidateSet('Retail', 'Ultimate')][string]$Edition,
    [ValidateSet('Menu', 'Pause', 'Gameplay')][string]$Surface = 'Menu',
    [string]$PriorRun,
    [switch]$SingleChange,
    [switch]$KeepButtons,
    [switch]$ReselectLayout,
    [string]$ExpectedValue,
    [string[]]$AttemptActions,
    [string]$AttemptScreen
)

$ErrorActionPreference = 'Stop'
$inventory = Get-Content (Join-Path $PSScriptRoot 'live_achievements_coverage.json') -Raw | ConvertFrom-Json
if ($Case -eq 'List') {
    $inventory.cases | Select-Object id, case, fixture, expected, remaining
    return
}

if (!$ProcessId -or !$ProfileRoot -or !$LogPath -or !$OutDir -or !$Backend -or !$Edition) {
    throw 'Supply the Windows game PID, disposable profile root, log file, evidence directory, backend, and edition.'
}

$caseEntry = $inventory.cases | Where-Object case -eq $Case
if ($Edition -notin $caseEntry.editions -or $Surface -notin $caseEntry.surfaces) {
    throw "$Case does not support $Edition from the $Surface surface. See the coverage inventory."
}
if ($SingleChange -and $Case -notin @('UltimateUnlockAll', 'RetailPowerups', 'Currency')) {
    throw 'SingleChange is available for Unlock All, Unlock Powerups, and Coins & Blitz Cred.'
}
$gameplayCase = $caseEntry.id -like 'GAME-*'
$displayCase = $caseEntry.id -like 'DISPLAY-*'
if ($gameplayCase -and (!$ExpectedValue -or !$AttemptActions -or !$AttemptScreen)) {
    throw 'Supply the expected saved value, inputs to start the next attempt, and an OCR pattern for gameplay.'
}
if ($displayCase -and $Case -notin @('DynamicResolutionFloor', 'WindowOrientation') -and !$ExpectedValue) { throw 'Supply the expected saved value.' }
if ($Case -in @('Force16By9', 'NativeMsaa', 'WindowOrientation') -and !$AttemptScreen) {
    throw 'Supply the OCR pattern for the resulting resolution, restart prompt, or gameplay HUD.'
}
if ($Case -eq 'ControllerFaceOrder' -and $ExpectedValue -notin @('Switch', 'Standard')) {
    throw 'Specify Switch or Standard as the destination button order.'
}

$profile = (Resolve-Path -LiteralPath $ProfileRoot).Path
$log = (Resolve-Path -LiteralPath $LogPath).Path
$game = Get-Process -Id $ProcessId
if ($game.ProcessName -ne 'rb_blitz') { throw "$ProcessId is not an rb_blitz process." }
$commandLine = (Get-CimInstance Win32_Process -Filter "ProcessId = $ProcessId").CommandLine
foreach ($flag in @("--user_data_root=$profile", "--log_file=$log", "--gpu_backend=$Backend")) {
    if ($commandLine -notmatch ('(?:^|\s)"?' + [regex]::Escape($flag) + '(?="?(?:\s|$))')) {
        throw "Launch the fixture game with the explicit argument '$flag'."
    }
}
$windowOwnerId = $ProcessId
$windowHandle = $game.MainWindowHandle
if ($commandLine -match '--window-host=([0-9a-fA-F]+)\.[0-9a-fA-F]+\.([0-9a-fA-F]+)') {
    $windowOwnerId = [Convert]::ToInt32($Matches[1], 16)
    $windowHandle = [IntPtr][Convert]::ToInt64($Matches[2], 16)
}
if (Test-Path -LiteralPath $OutDir) { throw 'Use a fresh evidence directory.' }
$evidence = (New-Item -ItemType Directory -Path $OutDir).FullName
$repoRoot = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$driveOut = [IO.Path]::GetRelativePath($repoRoot, $evidence)
$diagnostics = Join-Path (Split-Path $PSScriptRoot -Parent) 'diagnostics'
$unlockFile = Join-Path $profile 'achievements/5841122D.toml'
$settingsPage = 'Achievement Alerts'
$grantMessage = 'Unlock the four online achievements'
$awardPattern = 'Achievement unlocked: ([0-9a-fA-F]{8})'

function Assert-GameRunning {
    $game.Refresh()
    if ($game.HasExited) { throw "rb_blitz exited during $Case (PID $ProcessId)." }
}

function Save-Screen([string]$Tag, [string]$Expected) {
    Assert-GameRunning
    $shot = Join-Path $evidence "$Tag.png"
    & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $diagnostics 'capture_window.ps1') `
        -OutFile $shot -ProcessId $windowOwnerId -ClientArea | Out-Null
    if ($LASTEXITCODE -ne 0) { throw "Capture failed for $Tag." }
    $screenText = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $diagnostics 'ocr_image.ps1') -Path $shot
    if ($LASTEXITCODE -ne 0) { throw "OCR failed for $Tag." }
    $screen = ($screenText -join ' ') -replace '\s+', ' '
    Add-Content -LiteralPath (Join-Path $evidence 'screens.txt') -Value "$Tag $screen"
    if ($screen -notmatch $Expected) { throw "$Tag expected '$Expected' in screenshot. OCR found '$screen'." }
    return $screen
}

function Send-Input([string[]]$Actions) {
    Assert-GameRunning
    & (Join-Path $diagnostics 'drive_ui.ps1') -Actions ($Actions + 'wait:2') -ProcessId $windowOwnerId -OutDir $driveOut | Out-Null
    Assert-GameRunning
}

function Read-Log {
    return [string](Get-Content -LiteralPath $log -Raw)
}

function Read-LogDelta([int]$Offset) {
    $current = Read-Log
    if ($current.Length -lt $Offset) { throw 'The fixture log rotated during the test.' }
    return $current.Substring($Offset)
}

function Get-FocusedRow {
    $matches = [regex]::Matches((Read-Log), "settings_bridge: help '([^']+)'")
    if ($matches.Count) { return $matches[$matches.Count - 1].Groups[1].Value }
    return ''
}

function Assert-FocusedRow([string]$Symbol) {
    if ((Get-FocusedRow) -ne $Symbol) {
        throw "Highlight $Symbol and enable debug logging in the fixture."
    }
}

function Get-UnlockIds {
    if (!(Test-Path -LiteralPath $unlockFile)) { return }
    $saved = Get-Content -LiteralPath $unlockFile -Raw
    foreach ($match in [regex]::Matches($saved, '(?m)^\[unlocked\.(\d+)\]\s*\r?\nfiletime\s*=\s*[1-9]\d*')) {
        [uint32]$match.Groups[1].Value
    }
}

function Get-UnlockHash {
    if (!(Test-Path -LiteralPath $unlockFile)) { return '' }
    return (Get-FileHash -LiteralPath $unlockFile).Hash
}

function Open-GrantConfirmation([string]$Tag) {
    Assert-FocusedRow 'settings_unlock_online'
    Send-Input @('key:key_enter')
    Save-Screen $Tag $grantMessage | Out-Null
}

function Confirm-Grant {
    # The dialog opens with Close highlighted, then Unlock is one row down.
    Send-Input @('key:lstick_down', 'key:key_enter')
}

function Return-ToGrantRow {
    if ((Get-FocusedRow) -eq 'settings_unlock_all') { Send-Input @('key:lstick_down') }
    Assert-FocusedRow 'settings_unlock_online'
}

$initialLogOffset = (Read-Log).Length
$receipt = [ordered]@{
    caseId = $caseEntry.id
    pid = $ProcessId
    profileRoot = $profile
    edition = $Edition
    backend = $Backend
    surface = $Surface
    checks = @()
    status = 'failed'
}

try {
    if ($Case -eq 'WindowOrientation') {
        if ($commandLine -notmatch '--(?:ui\.)?fullscreen=false(?:\s|$|")') {
            throw 'Launch the resizable fixture with fullscreen disabled.'
        }
        Add-Type @"
using System;
using System.Runtime.InteropServices;
public static class BlitzOrientationWindow {
    [StructLayout(LayoutKind.Sequential)] public struct Rect { public int Left, Top, Right, Bottom; }
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr window, out Rect rect);
    [DllImport("user32.dll")] public static extern uint GetWindowThreadProcessId(IntPtr window, out uint process);
    [DllImport("user32.dll")] public static extern bool SetWindowPos(IntPtr window, IntPtr after, int x, int y, int width, int height, uint flags);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr window);
}
"@
        [uint32]$owner = 0
        $original = New-Object BlitzOrientationWindow+Rect
        $client = New-Object BlitzOrientationWindow+Rect
        if (![BlitzOrientationWindow]::GetWindowThreadProcessId($windowHandle, [ref]$owner) -or
            $owner -ne $windowOwnerId -or [BlitzOrientationWindow]::IsZoomed($windowHandle) -or
            ![BlitzOrientationWindow]::GetWindowRect($windowHandle, [ref]$original) -or
            ![BlitzOrientationWindow]::GetClientRect($windowHandle, [ref]$client)) {
            throw 'The fixture needs a restored window owned by the game.'
        }
        $chromeWidth = $original.Right - $original.Left - $client.Right
        $chromeHeight = $original.Bottom - $original.Top - $client.Bottom
        try {
            foreach ($shape in @(@{name='portrait';width=400;height=640}, @{name='landscape';width=800;height=460})) {
                $offset = (Read-Log).Length
                if (![BlitzOrientationWindow]::SetWindowPos($windowHandle, [IntPtr]::Zero, 0, 0,
                      ($shape.width + $chromeWidth), ($shape.height + $chromeHeight), 0x16)) {
                    throw "Could not resize the game to $($shape.name)."
                }
                $deadline = (Get-Date).AddSeconds(30)
                $matched = $false
                do {
                    Assert-GameRunning
                    $geometry = [regex]::Matches((Read-LogDelta $offset),
                        'desktop_geometry: guest version=\d+ surface=\d+ target=(\d+)x(\d+) drawable=(\d+)x(\d+)')
                    foreach ($entry in $geometry) {
                        $targetPortrait = [int]$entry.Groups[1].Value -lt [int]$entry.Groups[2].Value
                        $drawablePortrait = [int]$entry.Groups[3].Value -lt [int]$entry.Groups[4].Value
                        if ($targetPortrait -eq ($shape.name -eq 'portrait') -and $targetPortrait -eq $drawablePortrait) {
                            $matched = $true
                        }
                    }
                    if (!$matched) { Start-Sleep -Milliseconds 200 }
                } until ($matched -or (Get-Date) -ge $deadline)
                if (!$matched) { throw "The guest did not commit the $($shape.name) drawable." }
                $screen = Save-Screen $shape.name $AttemptScreen
                if ($Surface -in @('Menu', 'Pause') -and $screen -match '\bOrientation\b') {
                    throw 'The retired Orientation row is still visible.'
                }
                $receipt.checks += "The guest target followed the $($shape.name) window in the original PID."
            }
        } finally {
            [BlitzOrientationWindow]::SetWindowPos($windowHandle, [IntPtr]::Zero, $original.Left, $original.Top,
                ($original.Right - $original.Left), ($original.Bottom - $original.Top), 0x14) | Out-Null
        }
    } elseif ($Case -eq 'DynamicResolutionFloor') {
        Assert-FocusedRow 'settings_dynamic_resolution'
        Save-Screen '00-floor' 'Dynamic Res\.?\s*:\s*Off' | Out-Null
        Send-Input @('key:key_enter', 'key:lstick_left', 'key:lstick_right')
        Save-Screen '01-floor' 'Dynamic Res\.?\s*:\s*Off' | Out-Null
        if ((Read-LogDelta $initialLogOffset) -match "settings_apply: request mobile_render_scale_mode") {
            throw 'A mode change was queued while both resolution ceilings were 720p.'
        }
        $receipt.checks += 'The only mode remains Off at 720p after Confirm, Left and Right.'
    } elseif ($gameplayCase -or $displayCase) {
        $labelPattern = [regex]::Escape($caseEntry.label)
        $settingToken = [regex]::Escape(($caseEntry.setting -split '\.')[-1])
        $valuePattern = [regex]::Escape($ExpectedValue)
        $focusSymbol = if ($Case -eq 'NotePrecision') {
            $labelPattern = "\b$valuePattern\b"
            'settings_note_precision_' + $ExpectedValue.ToLowerInvariant()
        } else { $caseEntry.symbol }
        Assert-FocusedRow $focusSymbol
        Save-Screen '00-before' $labelPattern | Out-Null
        $offset = (Read-Log).Length
        Send-Input @('key:key_enter')
        $delta = Read-LogDelta $offset
        $request = [regex]::Match($delta, "settings_apply: request $settingToken rev=(\d+) gen=(\d+) boundary=$($caseEntry.boundary) old='[^']*' new='$valuePattern'")
        if (!$request.Success) { throw "The settings commit did not queue $ExpectedValue at the expected boundary." }
        $generation = $request.Groups[2].Value
        if ($gameplayCase) {
            $consumer = "settings_apply: consumer $settingToken rev=\d+ gen=$generation surface=song value='$valuePattern'"
            if ($delta -match $consumer) { throw 'The setting was acknowledged before starting the next attempt.' }
            Send-Input $AttemptActions
        } else {
            $ack = "settings_apply: ack $settingToken rev=\d+ gen=$generation"
            $consumer = if ($Case -eq 'NativeMsaa') { "$ack status=(?:failed|refused).*sample layout" } else {
                "$ack status=applied phase=applied running='$valuePattern'"
            }
            $deadline = (Get-Date).AddSeconds(15)
            while ((Read-LogDelta $offset) -notmatch $consumer -and (Get-Date) -lt $deadline) {
                Assert-GameRunning
                Start-Sleep -Milliseconds 200
            }
            if ($AttemptActions) { Send-Input $AttemptActions }
        }
        $afterPattern = if ($AttemptScreen) { $AttemptScreen } else { $labelPattern }
        $after = Save-Screen '01-after' $afterPattern
        if ($Case -eq 'PerformanceOverlay' -and $ExpectedValue -ne 'off') {
            foreach ($pattern in @('\d+\s*FPS', '\d+p\s*/\s*\d+p',
                                   '\d+(?:[.,]\d+)?\s*[GM]iB\s*/\s*\d+(?:[.,]\d+)?\s*[GM]iB')) {
                if ($after -notmatch $pattern) { throw "The overlay did not contain '$pattern': $after" }
            }
            $receipt.checks += 'The screenshot contains the three FPS, resolution and memory value lines.'
        }
        $delta = Read-LogDelta $offset
        if ($delta -notmatch $consumer) { throw 'The game did not report the expected result in the original process.' }
        $receipt.checks += if ($Case -eq 'NativeMsaa') { 'Native 2x reported the restart boundary on the original PID.' } else {
            "$($caseEntry.label) applied $ExpectedValue at $($caseEntry.boundary) on the original PID."
        }
    } elseif ($Case -eq 'ControllerFaceOrder') {
        Send-Input @('key:key_enter')
        $prompt = if ($ExpectedValue -eq 'Switch') { 'match Switch' } else { 'Restore standard' }
        $modal = Save-Screen '01-face-order' $prompt
        if ($modal -notmatch 'Keep Buttons' -or $modal -notmatch 'Swap Buttons') {
            throw 'Both layout choices must be visible.'
        }
        if ((Read-LogDelta $initialLogOffset) -match "settings_bridge: queued 'controller\.scheme'") {
            throw 'The layout applied before the confirmation.'
        }
        $choice = if ($KeepButtons) { @('key:key_enter') } else { @('key:lstick_down', 'key:key_enter') }
        Send-Input $choice
        $after = Save-Screen '02-layout-applied' 'Xbox|PlayStation|Switch|Others'
        if ($after -match 'Keep Buttons|Swap Buttons') { throw 'The layout prompt did not close.' }
        $delta = Read-LogDelta $initialLogOffset
        $artworkApplied = $delta -match "settings_apply: consumer scheme .*layout="
        if ($artworkApplied -eq [bool]$ReselectLayout) {
            throw 'Artwork application did not match whether the selected layout was already active.'
        }
        $swapped = $delta -match "settings_bridge: applied 'controller\.invert_face_buttons'"
        if ($swapped -eq [bool]$KeepButtons) { throw 'The menu button order did not match the selected action.' }
        $receipt.checks += if ($ReselectLayout) {
            'Reselecting the active Manual layout opened the prompt without applying the artwork again.'
        } else {
            'The selected Manual layout applied after the guest dialog resolved the menu button order.'
        }
    } elseif ($Case -eq 'CurrencyCost') {
        if (!$PriorRun) { throw 'Provide the Currency evidence directory with -PriorRun.' }
        $prior = Get-Content -LiteralPath (Join-Path $PriorRun 'receipt.json') -Raw | ConvertFrom-Json
        if ($prior.caseId -ne 'CUR-01' -or $prior.status -ne 'passed' -or $prior.pid -ne $ProcessId -or
            $prior.profileRoot -ne $profile -or $prior.edition -ne $Edition -or $prior.backend -ne $Backend -or
            $prior.currencyVisibility -notin @('Visible', 'Hidden')) {
            throw 'CurrencyCost requires a passed Currency receipt from the same running game.'
        }
        $screen = Save-Screen '01-powerup-cost' 'SELECT POWER.?UPS.*POINT DOUBLER|POINT DOUBLER.*SELECT POWER.?UPS'
        if ($screen -notmatch 'double all score multipliers') { throw 'Point Doubler description was not visible.' }
        $costVisible = $screen -match '\bCost\W+0\s+coins\b'
        if ($costVisible -ne ($prior.currencyVisibility -eq 'Visible')) {
            throw "Point Doubler cost visibility did not match $($prior.currencyVisibility). OCR found '$screen'."
        }
        $receipt.checks += "Point Doubler cost was $($prior.currencyVisibility) on the same PID."
    } elseif ($Case -eq 'OnlineReload') {
        if (!$PriorRun) { throw 'Provide the OnlineGrant evidence directory with -PriorRun.' }
        $prior = Get-Content -LiteralPath (Join-Path $PriorRun 'receipt.json') -Raw | ConvertFrom-Json
        if ($prior.caseId -ne 'ACH-05' -or $prior.status -ne 'passed' -or $prior.pid -eq $ProcessId -or
            $prior.profileRoot -ne $profile -or $prior.edition -ne $Edition -or $prior.backend -ne $Backend) {
            throw 'OnlineReload requires a passed OnlineGrant receipt and a fresh process using the same profile and backend.'
        }
        if ((Get-UnlockHash) -ne $prior.saveHash -or @(Get-UnlockIds).Count -ne 4) {
            throw 'The grant file changed across the relaunch.'
        }
        if ((Read-Log) -notmatch 'Loaded 4 persisted unlocks from') {
            throw 'The new process did not log the four persisted grants. Enable debug logging for this fixture.'
        }
        Save-Screen '01-reloaded' $settingsPage | Out-Null
        $receipt.checks += 'Fresh game loaded four persisted provider grants.'
    } elseif ($Case -eq 'OnlineGrant') {
        if (@(Get-UnlockIds).Count) { throw 'OnlineGrant requires a fresh achievement profile.' }
        Save-Screen '01-action' 'Unlock Online Achievements' | Out-Null
        $before = Get-UnlockHash
        Open-GrantConfirmation '02-cancel-dialog'
        Send-Input @('key:esc')
        Save-Screen '03-cancelled' $settingsPage | Out-Null
        if ((Get-UnlockHash) -ne $before -or (Read-LogDelta $initialLogOffset) -match $awardPattern) {
            throw 'Cancel changed the saved unlock state or granted an achievement.'
        }
        $receipt.checks += 'Cancel left the saved state unchanged.'

        Return-ToGrantRow
        $grantOffset = (Read-Log).Length
        Open-GrantConfirmation '04-confirm-dialog'
        Confirm-Grant
        Save-Screen '05-confirmed' $settingsPage | Out-Null
        $grantLog = Read-LogDelta $grantOffset
        $awardIds = @([regex]::Matches($grantLog, $awardPattern) | ForEach-Object {
            [Convert]::ToUInt32($_.Groups[1].Value, 16)
        })
        $savedIds = @(Get-UnlockIds)
        if ($awardIds.Count -ne 4 -or $savedIds.Count -ne 4 -or (Compare-Object $awardIds $savedIds)) {
            throw 'Confirmation must grant four distinct achievements and persist those IDs in the running game.'
        }
        $receipt.saveHash = Get-UnlockHash
        $savedAt = (Get-Item -LiteralPath $unlockFile).LastWriteTimeUtc
        $receipt.checks += 'Four awards match the persisted IDs.'

        Return-ToGrantRow
        $retryOffset = (Read-Log).Length
        Open-GrantConfirmation '06-retry-dialog'
        Confirm-Grant
        Save-Screen '07-retried' $settingsPage | Out-Null
        if ((Get-UnlockHash) -ne $receipt.saveHash -or (Get-Item -LiteralPath $unlockFile).LastWriteTimeUtc -ne $savedAt -or
            (Read-LogDelta $retryOffset) -match $awardPattern) {
            throw 'The second confirmation duplicated an award or rewrote the saved unlocks.'
        }
        $receipt.checks += 'A second confirmation returned without duplicate grants.'
    } else {
        $rows = @{
            Alerts = @{ symbol = 'settings_hide_achievements'; label = 'Achievement Alerts'; values = @('Visible', 'Hidden') }
            Size = @{ symbol = 'settings_achievement_size'; label = 'Achievement Size'; values = @('Small', 'Normal', 'Big') }
            UltimateUnlockAll = @{ symbol = 'settings_unlock_all'; label = 'Unlock All'; values = @('On', 'Off') }
            RetailPowerups = @{ symbol = 'settings_unlock_powerups'; label = 'Unlock Powerups'; values = @('On', 'Off') }
            Currency = @{ symbol = 'settings_show_currency'; label = 'Coins & Blitz Cred'; values = @('Visible', 'Hidden') }
            LibraryMusic = @{ symbol = 'settings_dlc_menu_songs'; label = 'Library Music'; values = @('On', 'Off') }
            MusicPlayer = @{ symbol = 'settings_music_player'; label = 'Music Player'; values = @('Visible', 'Hidden') }
            MusicNavigation = @{ symbol = 'settings_music_navigation'; label = 'Menu Music Navigation'; values = @('On', 'Off') }
        }
        $row = $rows[$Case]
        $label = [regex]::Escape($row.label)
        $pattern = "$label\W+($($row.values -join '|'))\b"
        $screen = Save-Screen '00-before' $pattern
        $start = [regex]::Match($screen, $pattern, 'IgnoreCase').Groups[1].Value
        $index = [array]::IndexOf($row.values, ($row.values | Where-Object { $_ -eq $start }))
        $changes = if ($SingleChange) { 1 } else { $row.values.Count }
        for ($step = 1; $step -le $changes; ++$step) {
            Assert-FocusedRow $row.symbol
            $offset = (Read-Log).Length
            $expected = $row.values[($index + $step) % $row.values.Count]
            Send-Input @('key:key_enter')
            Save-Screen ("{0:00}-{1}" -f $step, $expected) "$label\W+$expected\b" | Out-Null
            $delta = Read-LogDelta $offset
            if ($delta -notmatch "settings_bridge: applied '$([regex]::Escape($caseEntry.setting))' to the running game") {
                throw "$($row.label) changed to $expected without a live-apply receipt."
            }
            $receipt.checks += "$($row.label) applied $expected."
            if ($Case -eq 'Currency') { $receipt.currencyVisibility = $expected }
            if ($Case -eq 'LibraryMusic') {
                $source = if ($expected -eq 'On') { 'library' } else { 'title soundtrack' }
                $deadline = (Get-Date).AddSeconds(15)
                do {
                    Assert-GameRunning
                    $switched = (Read-LogDelta $offset) -match "shell_music: live music source is $source"
                    if (-not $switched) { Start-Sleep -Milliseconds 200 }
                } until ($switched -or (Get-Date) -ge $deadline)
                if (-not $switched) { throw "The audio thread did not apply $source in the original process." }
                $receipt.checks += "ShellMusic switched to $source."
            }
        }
    }
    Assert-GameRunning
    $receipt.status = 'passed'
} finally {
    $receipt | ConvertTo-Json -Depth 4 | Set-Content -LiteralPath (Join-Path $evidence 'receipt.json')
    Read-LogDelta $initialLogOffset | Set-Content -LiteralPath (Join-Path $evidence 'game-log-delta.txt')
}
Write-Host "Passed $($caseEntry.id). Evidence is in $evidence."
