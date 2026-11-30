# Drive the identified shader-run game process via native menu input. The
# launcher owns the profile, log lifetime, timeout and graceful shutdown.
param(
    [Parameter(Mandatory = $true)][int]$ProcessId,
    [Parameter(Mandatory = $true)][string]$LogPath,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [ValidateSet('pilot', 'venue', 'retail')][string]$Route = 'pilot',
    [switch]$NoPowerup,
    [ValidateRange(2, 2000)][int]$SongRow = 2,
    [string]$SongName = 'ONE WEEK',
    [ValidateSet('key_enter', 'a')][string]$SelectKey = 'key_enter',
    [ValidateSet('esc', 'b')][string]$BackKey = 'esc',
    [ValidateRange(1, 900)][int]$TimeoutSec = 120,
    [ValidateRange(1, 900)][int]$SongTimeoutSec = 420,
    [ValidateRange(0, 420)][int]$VenueSeconds = 0,
    [ValidateRange(0, 400)][int]$PerformanceEndSeconds = 0,
    [switch]$CaptureThroughResults,
    [switch]$FullSong
)

$ErrorActionPreference = 'Stop'
$game = Get-Process -Id $ProcessId
$diagnostics = Join-Path $PSScriptRoot '..\diagnostics'
$driver = Join-Path $diagnostics 'drive_ui.ps1'
$evidenceFile = Join-Path $OutDir 'checkpoints.jsonl'
$utf8 = [Text.UTF8Encoding]::new($false)
$legacyMenu = $SelectKey -eq 'a'
$runPowerup = $Route -eq 'pilot' -and -not $NoPowerup
$padFile = $env:RBBLITZ_PROBE_PAD_FILE
$script:padSerial = 0
$script:routeLog = $null
$script:traceUs = [long]0
$script:step = 'title'
New-Item -ItemType Directory -Force -Path $OutDir | Out-Null
if (Test-Path -LiteralPath $evidenceFile) { throw "Evidence already exists at $evidenceFile" }
if ($padFile -and [IO.Path]::GetFullPath($padFile) -ne [IO.Path]::GetFullPath((Join-Path $OutDir 'pad.txt'))) {
    throw 'The diagnostic pad must be configured as pad.txt in this run directory'
}
if ($padFile -and (Test-Path -LiteralPath $padFile)) { throw "A pad command already exists at $padFile" }
Add-Type -AssemblyName System.Drawing

function Invoke-Diagnostic([string]$Name, [string[]]$Arguments) {
    $output = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $diagnostics $Name) @Arguments
    if ($LASTEXITCODE -ne 0) { throw "$Name exited with code $LASTEXITCODE" }
    return $output
}

function Write-PadCommand([int]$Buttons) {
    $script:padSerial++
    $pending = "$padFile.pending"
    [IO.File]::WriteAllText($pending, ('{0} 0x{1:x4}' -f $script:padSerial, $Buttons), $utf8)
    try {
        # The reader briefly opens the destination. Retry a sharing conflict
        # while keeping the command whole and the current serial unchanged.
        for ($try = 0; $try -lt 12; $try++) {
            try {
                if ([IO.File]::Exists($padFile)) { [IO.File]::Replace($pending, $padFile, [NullString]::Value) }
                else { [IO.File]::Move($pending, $padFile) }
                return
            } catch [System.IO.IOException] {
                if ($try -eq 11) { throw }
                Start-Sleep -Milliseconds 20
            }
        }
    } finally {
        if ([IO.File]::Exists($pending)) { [IO.File]::Delete($pending) }
    }
}

function Wait-PadCommands([string[]]$Expected) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        $latest = Read-RunLog
        $missing = @($Expected | Where-Object { $latest -notmatch $_ })
        if (-not $missing.Count) { return }
        Start-Sleep -Milliseconds 60
    } while ($clock.Elapsed.TotalSeconds -lt 6)
    throw "Game did not acknowledge diagnostic pad commands: $($missing -join ', ')"
}

$padButtons = @{
    'key:key_enter' = 0x1000; 'key:a' = 0x1000; 'key:esc' = 0x2000; 'key:b' = 0x2000
    'key:pause' = 0x0010; 'key:up' = 0x0001; 'key:down' = 0x0002
    'key:left' = 0x0004; 'key:right' = 0x0008
}

function Drive([string[]]$Actions) {
    if (-not $padFile) {
        $keys = @($Actions | ForEach-Object { if ($_ -eq 'key:pause') { 'key:esc' } else { $_ } })
        & $driver -ProcessId $ProcessId -Actions $keys -OutDir 'out/shader-run' | Out-Null
        return
    }
    foreach ($action in $Actions) {
        if (-not $padButtons.ContainsKey($action)) { throw "No diagnostic pad binding for $action" }
        Write-PadCommand $padButtons[$action]
        Wait-PadCommands ('input: diagnostic pad serial {0} buttons 0x{1:x4}(?:\s|$)' -f $script:padSerial, $padButtons[$action])
        # The game holds each pulse for 180 ms. Allow a neutral poll before
        # publishing another button, including a repeat of the same direction.
        Start-Sleep -Milliseconds 220
    }
}

function Move-Menu([string]$Direction, [int]$Count = 1) {
    if ($legacyMenu -and -not $padFile) { $Direction = "lstick_$Direction" }
    if ($Count -gt 0) { Drive (@("key:$Direction") * $Count) }
}

function Read-RunLog {
    $game.Refresh()
    if ($game.HasExited) { throw "Game exited before checkpoint $script:step" }
    if (-not $script:routeLog) {
        $script:routeLog = @{
            Offset = [long]0
            Creation = $null
            Boundary = ''
            Pending = ''
            SkippingLongLine = $false
            Bytes = [byte[]]::new(65536)
            Chars = [char[]]::new($utf8.GetMaxCharCount(65536))
            Decoder = $utf8.GetDecoder()
            Markers = @{
                Boot = 'ultimate: '
                Pad = 'input: diagnostic pad serial '
                Phase = 'shader_trace: phase='
                Context = 'shader_trace: ui_context='
                Powerup = 'shader_run: powerup activated '
                Probe = 'framerate_probe:'
            }
            Rows = [ordered]@{
                Boot = [Collections.Generic.Queue[string]]::new()
                Pad = [Collections.Generic.Queue[string]]::new()
                Phase = [Collections.Generic.Queue[string]]::new()
                Context = [Collections.Generic.Queue[string]]::new()
                Powerup = [Collections.Generic.Queue[string]]::new()
                Probe = [Collections.Generic.Queue[string]]::new()
            }
            Limits = @{ Boot = 8; Pad = 64; Phase = 64; Context = 256; Powerup = 64; Probe = 1 }
            Text = ''
        }
    }
    $log = $script:routeLog
    $stream = $null
    $changed = $false
    try {
        $share = [IO.FileShare]::ReadWrite -bor [IO.FileShare]::Delete
        $stream = [IO.File]::Open($LogPath, [IO.FileMode]::Open, [IO.FileAccess]::Read, $share)
        $creation = [IO.File]::GetCreationTimeUtc($LogPath)
        $limit = $stream.Length
        $reset = $creation -ne $log.Creation -or $limit -lt $log.Offset
        if (-not $reset -and $log.Offset) {
            # Check the previous byte boundary as well as length for a log
            # replaced or truncated and already grown before the next poll.
            $tail = [int][Math]::Min(64, $log.Offset)
            $stream.Position = $log.Offset - $tail
            $reset = $stream.Read($log.Bytes, 0, $tail) -ne $tail -or
                [Convert]::ToBase64String($log.Bytes, 0, $tail) -ne $log.Boundary
        }
        if (-not $reset -and $log.Offset -eq $limit) { return $log.Text }
        if ($reset) {
            $log.Offset = [long]0
            $log.Creation = $creation
            $log.Boundary = ''
            $log.Pending = ''
            $log.SkippingLongLine = $false
            $log.Decoder.Reset()
            # Boot evidence remains relevant to the same running process.
            foreach ($kind in $log.Rows.Keys) {
                if ($kind -ne 'Boot') { $log.Rows[$kind].Clear() }
            }
        }
        $changed = $reset
        $stream.Position = $log.Offset
        while ($log.Offset -lt $limit) {
            $count = $stream.Read($log.Bytes, 0, [int][Math]::Min($log.Bytes.Length, $limit - $log.Offset))
            if (-not $count) { break }
            $log.Offset += $count
            $characters = $log.Decoder.GetChars($log.Bytes, 0, $count, $log.Chars, 0, $false)
            $chunk = $log.Pending + [string]::new($log.Chars, 0, $characters)
            $log.Pending = ''
            if ($log.SkippingLongLine) {
                $firstLineEnd = $chunk.IndexOf("`n")
                if ($firstLineEnd -lt 0) { continue }
                $log.SkippingLongLine = $false
                $chunk = $chunk.Substring($firstLineEnd + 1)
            }
            $lastLineEnd = $chunk.LastIndexOf("`n")
            $log.Pending = $chunk.Substring($lastLineEnd + 1)
            if ($log.Pending.Length -gt 65536) {
                $log.Pending = ''
                $log.SkippingLongLine = $true
            }
            if ($lastLineEnd -lt 0) { continue }
            foreach ($kind in $log.Rows.Keys) {
                $marker = $log.Markers[$kind]
                $records = $log.Rows[$kind]
                $cursor = 0
                while ($cursor -lt $lastLineEnd) {
                    $hit = $chunk.IndexOf($marker, $cursor, $lastLineEnd - $cursor, [StringComparison]::Ordinal)
                    if ($hit -lt 0) { break }
                    $lineStart = $chunk.LastIndexOf([char]10, $hit) + 1
                    $lineEnd = $chunk.IndexOf([char]10, $hit)
                    $line = $chunk.Substring($lineStart, $lineEnd - $lineStart)
                    $cursor = $lineEnd + 1
                    if ($kind -eq 'Boot' -and $line -notmatch 'ultimate: (?:off,|no payload at |payload |forced on but neither)') { continue }
                    $records.Enqueue($line)
                    if ($records.Count -gt $log.Limits[$kind]) { $null = $records.Dequeue() }
                    $changed = $true
                }
            }
        }
        if ($log.Offset) {
            $tail = [int][Math]::Min(64, $log.Offset)
            $stream.Position = $log.Offset - $tail
            $read = $stream.Read($log.Bytes, 0, $tail)
            $log.Boundary = [Convert]::ToBase64String($log.Bytes, 0, $read)
        }
    } catch [System.IO.IOException] {
        # Opening may race a log refresh. Retain the last complete records.
    } finally {
        if ($stream) { $stream.Dispose() }
    }
    if ($changed) {
        $log.Text = ($log.Rows.Values | ForEach-Object { $_.ToArray() }) -join "`n"
    }
    return $log.Text
}

function Read-Trace([string]$Pattern, [long]$AfterUs, [switch]$Current) {
    $log = Read-RunLog
    $events = [regex]::Matches($log, "(?m)$Pattern[^\r\n]*?\bt_us=(?<time>\d+)")
    if ($events.Count -eq 0) { return }
    $event = $events[$events.Count - 1]
    if ([long]$event.Groups['time'].Value -le $AfterUs) { return }
    if ($Current) {
        $state = if ($Pattern.StartsWith('shader_trace: phase=')) { 'phase=\S+ [^\r\n]*?\b' } else { 'ui_context=\S+ ' }
        $contexts = [regex]::Matches($log, "(?m)shader_trace: $($state)t_us=(?<time>\d+)")
        if ($contexts.Count -eq 0 -or $contexts[$contexts.Count - 1].Groups['time'].Value -ne $event.Groups['time'].Value) { return }
    }
    return $event
}

function Wait-Trace([string]$Pattern, [long]$AfterUs, [int]$Seconds = $TimeoutSec, [switch]$Current) {
    $clock = [Diagnostics.Stopwatch]::StartNew()
    do {
        $event = Read-Trace $Pattern $AfterUs -Current:$Current
        if ($event) { return $event }
        Start-Sleep -Milliseconds 250
    } while ($clock.Elapsed.TotalSeconds -lt $Seconds)
    throw "Timed out after ${Seconds}s at $script:step waiting for $Pattern"
}

function Capture([string]$Name) {
    $path = Join-Path $OutDir "$Name.png"
    Invoke-Diagnostic 'capture_window.ps1' @('-OutFile', $path, '-ProcessId', "$ProcessId") | Out-Null
    $image = [Drawing.Bitmap]::new($path)
    try {
        # Sample the inner client area so a decorated black window fails too.
        $colors = [Collections.Generic.HashSet[int]]::new()
        foreach ($y in @(0.2, 0.35, 0.5, 0.65, 0.8)) {
            foreach ($x in @(0.2, 0.35, 0.5, 0.65, 0.8)) {
                $colors.Add($image.GetPixel([int]($x * $image.Width), [int]($y * $image.Height)).ToArgb()) | Out-Null
            }
        }
        if ($colors.Count -lt 3) { throw "Uniform output at $Name" }
    } finally { $image.Dispose() }
    return $path
}

function Read-ScreenText([string]$Path, [string]$SongCardPattern = '') {
    $size = [Drawing.Image]::FromFile($Path)
    try {
        $width = $size.Width
        $height = $size.Height
    }
    finally { $size.Dispose() }
    $scale = if ($width -gt 2000 -or $height -gt 2000) { '1' } else { '2' }
    $text = ((Invoke-Diagnostic 'ocr_image.ps1' @('-Path', $Path, '-GrayscaleScale', $scale)) -join ' ').ToUpperInvariant()
    if ($SongCardPattern -and $text -notmatch $SongCardPattern -and $width -gt $height) {
        # Cropping the right-hand song card allows small loadout text to be upscaled on wide captures.
        $left = [int][Math]::Floor($width / 2)
        $cropWidth = $width - $left
        $crop = "$left,0,$cropWidth,$height"
        $scale = if ($cropWidth -gt 2000 -or $height -gt 2000) { '1' } else { '2' }
        $card = Invoke-Diagnostic 'ocr_image.ps1' @('-Path', $Path, '-GrayscaleScale', $scale, '-Crop', $crop)
        $text += ' ' + ($card -join ' ').ToUpperInvariant()
    }
    return $text
}

function Record([string]$Name, $Event, [string]$Image, [string]$ScreenText = '', [string]$Status = 'passed', [switch]$Sample) {
    $time = if ($Event -and -not $Sample) { [long]$Event.Groups['time'].Value } else { $null }
    $line = [ordered]@{
        checkpoint = $Name
        route = $Route
        utc = [DateTimeOffset]::UtcNow.ToString('o')
        trace_us = $time
        guest_state = if ($Event) { $Event.Value } else { $null }
        capture = if ($Image) { [IO.Path]::GetFileName($Image) } else { $null }
        render_verified = [bool]$Image
        screen_text = $ScreenText
        status = $Status
    } | ConvertTo-Json -Compress
    [IO.File]::AppendAllText($evidenceFile, $line + [Environment]::NewLine, $utf8)
    Write-Host "$Name $Status"
}

function Confirm-Screen([string]$Name, [string]$Pattern, [string]$Needle = '', [int]$Seconds = $TimeoutSec) {
    $script:step = $Name
    # Matched performance runs avoid screen capture/OCR at routine checkpoints.
    # Check song identity and wait for the loading screen's actual begin prompt.
    if ($PerformanceEndSeconds -and $Name -notin @('loadout', 'song_loading', 'results')) {
        $event = Wait-Trace $Pattern $script:traceUs $Seconds -Current
        $script:traceUs = [long]$event.Groups['time'].Value
        Record $Name $event '' '' 'guest_state_only'
        return
    }
    $last = ''
    $clock = [Diagnostics.Stopwatch]::StartNew()
    $afterUs = $script:traceUs
    do {
        $event = Read-Trace $Pattern $afterUs -Current
        if ($event) {
            try {
                $image = Capture $Name
                if ($Needle) {
                    $cardPattern = if ($Name -in @('loadout', 'results')) { $Needle } else { '' }
                    $last = Read-ScreenText $image $cardPattern
                }
            } catch {
                $last = $_.Exception.Message
                Start-Sleep -Milliseconds 250
                continue
            }
            $verified = Read-Trace $Pattern $afterUs -Current
            if ((-not $Needle -or $last -match $Needle) -and $verified -and
                $verified.Groups['time'].Value -eq $event.Groups['time'].Value) {
                $script:traceUs = [long]$event.Groups['time'].Value
                Record $Name $event $image $last
                return
            }
        }
        Start-Sleep -Milliseconds 300
    } while ($clock.Elapsed.TotalSeconds -lt $Seconds)
    throw "Timed out at $Name waiting for $Pattern with text '$Needle'; last capture: $last"
}

function Confirm-PerformanceWindow {
    $script:step = 'performance_window'
    $stopwatch = [Diagnostics.Stopwatch]::StartNew()
    $end = 1000 * $PerformanceEndSeconds
    do {
        $log = Read-RunLog
        $last = $log.LastIndexOf('framerate_probe:')
        if ($last -ge 0) {
            $probe = [regex]::Match($log.Substring($last), '^framerate_probe:[^\r\n]*?song_clock_samples=(?<count>\d+) song_clock_raw=(?<clock>\S+)')
            $position = 0.0
            if ($probe.Success -and [int]$probe.Groups['count'].Value -gt 0 -and
                [double]::TryParse($probe.Groups['clock'].Value, [Globalization.NumberStyles]::Float,
                    [Globalization.CultureInfo]::InvariantCulture, [ref]$position) -and $position -ge $end) {
                Record $script:step $probe '' '' 'guest_state_only' -Sample
                return
            }
        }
        Start-Sleep -Seconds 1
    } while ($stopwatch.Elapsed.TotalSeconds -lt $SongTimeoutSec)
    throw "Song clock did not reach $PerformanceEndSeconds seconds"
}

$title = 'shader_trace: ui_context=splash_screen/splash_panel/start\.but/stable'
$menu = 'shader_trace: ui_context=splash_screen/splash_panel/start\.lst/stable'
$preparationScreen = 'shader_trace: ui_context=server_connect_screen/server_connect_panel/[^/]*/stable'
$help = 'shader_trace: ui_context=(options|help|settings|how_to_play)[^ /]*/[^/]+/[^/]*/stable'
$list = 'shader_trace: ui_context=song_select_screen/song_select_panel/songs\.lst/stable'
$loadout = 'shader_trace: ui_context=powerup_select_screen/powerup_select_panel/powerup_select\.lst/stable'
$load = 'shader_trace: ui_context=loading_screen/[^/]+/[^/]*/stable'
$playing = 'shader_trace: phase=active_song '
$paused = 'shader_trace: ui_context=game_screen/pause_panel/[^/]*/stable'
$results = 'shader_trace: ui_context=(results_breakdown|career_results)_screen/[^/]+/[^/]*/stable'
# OCR may join adjacent glyph groups in the game's condensed song-title font.
$SongTitlePattern = ([regex]::Escape($SongName) -replace '\\ ', '\s*')

try {
    Confirm-Screen 'title' $title 'TO START|PRESS START'
    $boot = Read-RunLog
    if ($Route -eq 'retail') {
        if ($boot -notmatch 'ultimate: (?:off,|no payload at ).*booting the retail game data') {
            throw 'The game log does not confirm that the retail fixture booted'
        }
    } elseif ($boot -notmatch 'ultimate: payload [^\r\n]+, patches 0x[0-9a-f]+' -or $boot -match 'ultimate: forced on but neither') {
        throw 'The game log does not confirm that the Ultimate fixture booted'
    }
    Drive @("key:$SelectKey")
    $script:step = 'post_a_loading'
    $post = Wait-Trace 'shader_trace: phase=post_a_loading ' $script:traceUs
    $script:traceUs = [long]$post.Groups['time'].Value
    $postImage = ''
    if (-not $PerformanceEndSeconds -and (Read-Trace $preparationScreen $script:traceUs -Current)) {
        try {
            $capture = Capture $script:step
            if (Read-Trace $preparationScreen $script:traceUs -Current) { $postImage = $capture }
        } catch [System.Management.Automation.RuntimeException] { }
    }
    if ($postImage) { Record $script:step $post $postImage }
    else { Record $script:step $post '' '' 'guest_state_only' }
    Confirm-Screen 'main_menu' $menu 'HELP.{0,8}OPTIONS|LEADERBOARDS'

    Move-Menu 'up' 6
    Move-Menu 'down' 3
    Drive @("key:$SelectKey")
    Confirm-Screen 'help_options' $help
    Drive @("key:$BackKey")
    Confirm-Screen 'return_to_main_menu' $menu
    Move-Menu 'up' 6
    Drive @("key:$SelectKey")
    Confirm-Screen 'song_list' $list
    Move-Menu 'up' 6
    Move-Menu 'down' ($SongRow - 1)
    Drive @("key:$SelectKey")

    if ($Route -ne 'retail') {
        Confirm-Screen 'loadout' $loadout $SongTitlePattern
        if ($runPowerup) {
            Drive @("key:$SelectKey")
            $choices = 'shader_trace: ui_context=powerup_select_screen/powerup_select_panel/active_powerups\.lst/stable'
            Confirm-Screen 'active_powerup_choices' $choices
            $selected = ''
            for ($choice = 0; $choice -lt 9; $choice++) {
                $image = Capture 'powerup_selection'
                $selected = Read-ScreenText $image
                if ($selected -match 'POINT\s+DOUBLER') { break }
                Move-Menu 'right'
            }
            if ($selected -notmatch 'POINT\s+DOUBLER') { throw "Point Doubler was not recognized in the loadout: $selected" }
            Drive @("key:$SelectKey")
            Confirm-Screen 'equipped_powerup' $loadout
        }
        # Four cards in native order: the three slots followed by Play Song.
        Move-Menu 'right' 3
        Drive @("key:$SelectKey")
    }

    Confirm-Screen 'song_loading' $load 'BEGIN'
    Drive @("key:$SelectKey")
    Confirm-Screen 'active_gameplay' $playing

    if ($runPowerup) {
        $script:step = 'powerup_activated'
        $effect = Wait-Trace 'shader_run: powerup activated attempt=\d+ effect=overdrive ' $script:traceUs 15
        if ($PerformanceEndSeconds) { Record $script:step $effect '' '' 'guest_state_only' }
        else { Record $script:step $effect (Capture $script:step) }
        $script:traceUs = [long]$effect.Groups['time'].Value
    }

    if ($PerformanceEndSeconds) { Confirm-PerformanceWindow }

    if (-not $PerformanceEndSeconds -or $CaptureThroughResults) {
        Drive @('key:pause')
        Confirm-Screen 'pause' $paused
        Drive @('key:pause')
        Confirm-Screen 'resume' $playing
    }

    if ($PerformanceEndSeconds) {
        if ($Route -eq 'retail' -or $CaptureThroughResults -or $FullSong) {
            Confirm-Screen 'results' $results $SongTitlePattern $SongTimeoutSec
        }
    } elseif ($Route -ne 'retail' -and $VenueSeconds -gt 0) {
        Start-Sleep -Seconds $VenueSeconds
        $script:step = if ($Route -eq 'venue') { 'venue_sample' } else { 'gameplay_sample' }
        $event = Read-Trace $playing 0 -Current
        if (-not $event) { throw 'The song ended before the gameplay sample completed' }
        $image = Capture $script:step
        if (-not (Read-Trace $playing 0 -Current)) { throw 'Gameplay ended during the capture' }
        Record $script:step $event $image -Sample
    } else {
        Confirm-Screen 'results' $results $SongTitlePattern $SongTimeoutSec
    }
} catch {
    $message = $_.Exception.Message
    try { Capture 'failed' | Out-Null } catch { }
    Record $script:step $null '' $message 'failed'
    throw $message
} finally {
    if ($padFile -and $script:padSerial -gt 0) { Write-PadCommand 0 }
}
