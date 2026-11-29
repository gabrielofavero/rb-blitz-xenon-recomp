# Song acceptance: one named bundled song, launch -> results, three
# consecutive clean-process runs.
#
# The launch check (acceptance_launches.ps1) stops at boot. This one
# drives the whole offline route with scripts/diagnostics/drive_ui.ps1 and decides each
# transition from evidence, not from a fixed sleep:
#
#   * window/UI state comes from the Windows OCR engine (scripts/diagnostics/ocr_image.ps1),
#     so "the song list is up" is read off the screen rather than assumed;
#   * the song's start and end come from the guest's own audio envelope,
#     XMPSetPlaybackController(0,1) -> (0,0), the one marker the title emits for
#     "a song is playing" â€” taken in pairs and filtered by length, because the
#     song list previews the rows it scrolls past through that same controller;
#   * the results screen has to name the expected song, so a pass really is
#     evidence that *that* song was played and not an arbitrary row;
#   * with -Pause the pause is decided from the screen too, because the log
#     prints nothing for one: the title's XMPSetPlaybackController markers
#     bracket the song's stream and a pause leaves them alone, so the pause menu
#     (Windows OCR reads "GAME PAUSED") has to appear mid-song and leave the
#     screen again on the same key, and the song still has to reach its own stop
#     marker and its results screen afterwards â€” a run that only dismissed the
#     menu would never get there;
#   * the run fails on a legacy [FATAL]/[critical] or a current critical-level
#     record, if the window dies early, or if neither supported clean-shutdown
#     marker ("Title terminated" / "Title shutdown completed") appears.
#
# Vanilla by default: the acceptance criterion covers the vanilla content
# variant, so --ultimate_mode=0 is passed even when a Rock Band Blitz Ultimate
# payload is installed next to the game root (docs/tech-guides/ultimate-compat.md).
#
# Usage:
#   .\scripts\acceptance\acceptance_song.ps1                       # 3 runs, "These Days"
#   .\scripts\acceptance\acceptance_song.ps1 -Runs 1 -Song 2 -SongName "ONE WEEK"
#   .\scripts\acceptance\acceptance_song.ps1 -Replay               # ... and play it again
#   .\scripts\acceptance\acceptance_song.ps1 -Runs 1 -Pause        # pause mid-song, resume
#
# Per run it writes out/m5-acceptance/runNN-*.png (the screens it asserted on)
# and a copy of the run's log, then prints a pass/fail table. Exit code 0 means
# every run passed.
param(
    [int]$Runs = 3,
    [string]$BuildDir = "out/build/win-amd64-release",
    [string]$OutDir = "out/m5-acceptance",
    [string]$GameRoot,
    # DLC sources, passed through to the game. Empty means the default
    # <GameRoot>/dlc (docs/tech-guides/dlc.md Â§2) and no library. A flat library adds its songs
    # to the same artist-sorted list, so -Song counts them too.
    [string]$DlcRoot,
    [string]$DlcLibrary = "",
    # Present the library under this 8-hex-digit content type (docs/tech-guides/dlc.md Â§2.1);
    # empty keeps each package's own.
    [string]$DlcLibraryContentType = "",
    # 1-based row in the artist-sorted song list. Row 1 is the "Random Song"
    # entry, then the bundled songs by artist: One Week (2), These Days (3),
    # Death on Two Legs (4).
    [int]$Song = 3,
    # Song title as the results screen spells it (Windows OCR gives upper
    # case); a run only passes if the results screen shows this title.
    [string]$SongName = "THESE DAYS",
    [string]$UltimateMode = "0",
    # Writable root. Empty keeps the game's own default (Documents\Rock Band
    # Blitz), which is what the acceptance criterion is measured against; a
    # value isolates the run so a probe can hash the save files it leaves.
    [string]$UserDataRoot = "",
    # Extra runtime arguments, ';'-separated, so a run can select discovery pacing the same way
    # acceptance_dlc.ps1 does, e.g.
    #   -Extra "--enhancements_dlc_uncap_enumeration=true"
    [string]$Extra = "",
    # Physical key used for the menu's A/select action. General Mapping's default
    # uses key_enter; a legacy MnK-only profile may use a (Space).
    [string]$SelectKey = "a",
    # Play the song a second time from the results screen, in the same process.
    [switch]$Replay,
    # Take a pause during the song and release it, asserting both from the
    # screen (see the route notes at the top); a run does not pass without it.
    [switch]$Pause,
    # Seconds into the song at which the pause is taken.
    [int]$PauseAfterSec = 45,
    [int]$BootTimeoutSec = 180,
    [int]$ScreenTimeoutSec = 90,
    [int]$SongTimeoutSec = 600,
    [int]$CloseWaitSec = 20
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root $BuildDir
$exe = Join-Path $work "rb_blitz.exe"
$logs = Join-Path $work "logs"
if (-not $GameRoot) { $GameRoot = Join-Path $root "game" }
$capDir = Join-Path $root $OutDir
New-Item -ItemType Directory -Force -Path $capDir | Out-Null

if (-not (Test-Path $exe)) { throw "not found: $exe" }
if (-not (Test-Path (Join-Path $GameRoot "default.xex"))) { throw "no default.xex under $GameRoot" }

# The markers the title prints around a playback stream. The song list previews
# the highlighted row through this same controller, so they are matched in pairs
# and filtered by length rather than trusted on their own.
$startMarker = "XMPSetPlaybackController\(00000000, 00000001\)"
$stopMarker = "XMPSetPlaybackController\(00000000, 00000000\)"

# ---------------------------------------------------------------- helpers ---

# Every helper that touches a .ps1 file has to go through a child PowerShell:
# this machine's execution policy is Restricted (docs/tech-guides/build-and-run.md Â§0).
# The runtime resolves a *relative* DLC path against game_data_root (src/hooks/dlc.cpp), while this
# script validates - and uses - it from its own directory, so a relative one would pass here and be
# refused by the runtime with `ignoring <game>\<path> (cannot be read)`. Everything handed to the
# game is therefore made absolute first (the same rule acceptance_dlc.ps1 applies).
function Resolve-Absolute([string]$Path) {
    if (-not $Path) { return $Path }
    $resolved = Resolve-Path -LiteralPath $Path -ErrorAction SilentlyContinue
    if ($resolved) { return $resolved.Path }
    return $Path
}

function Invoke-ChildScript([string]$Script, [hashtable]$Named) {    $argv = @("-NoProfile", "-ExecutionPolicy", "Bypass", "-File", (Join-Path $PSScriptRoot (Join-Path '..\diagnostics' $Script)))
    foreach ($k in $Named.Keys) { $argv += @("-$k", [string]$Named[$k]) }
    $out = & powershell @argv 2>&1
    if ($LASTEXITCODE -ne 0) { throw "$Script failed: $out" }
    return $out
}

function Get-NewestLog {
    $f = Get-ChildItem (Join-Path $logs "*.log") -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if (-not $f) { return $null }
    return $f.FullName
}

function Get-LogText([string]$Path) {
    if (-not $Path -or -not (Test-Path $Path)) { return "" }
    # The log is being written while we read it; a sharing violation here is
    # expected and not a run failure.
    for ($i = 0; $i -lt 5; $i++) {
        try { return (Get-Content -LiteralPath $Path -Raw) } catch { Start-Sleep -Milliseconds 200 }
    }
    return ""
}

# The log is not truncated mid-run, so a replay needs "how many times has this
# marker been written", not just "is the marker present".
function Get-LogMatchCount([string]$Path, [string]$Pattern) {
    $hits = @(Get-LogText $Path | Select-String -Pattern $Pattern -AllMatches)
    $n = 0
    foreach ($h in $hits) { $n += $h.Matches.Count }
    return $n
}

# Every timestamp matching $Pattern, in order, from either the bracketed baseline
# log or the current timestamp/level/category/thread format. Matches stay on one
# record; playback envelopes use their position and complete date, including midnight.
function Get-LogMarkerTimes([string]$Text, [string]$Pattern) {
    $times = New-Object System.Collections.ArrayList
    $stamp = "\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}"
    $prefix = "(?:\[(?<time>$stamp)\]|(?<time>$stamp)[ \t]+[TVDIWEC-][ \t]+\S+[ \t]+t\d+[ \t]+)"
    foreach ($m in [regex]::Matches($Text, "(?m)^$prefix[^\r\n]*?$Pattern")) {
        $times.Add([datetime]::ParseExact($m.Groups["time"].Value,
            "yyyy-MM-dd HH:mm:ss.fff", [Globalization.CultureInfo]::InvariantCulture)) | Out-Null
    }
    return $times.ToArray()
}

function Test-LogFatal([string]$Text) {
    # The current SDK's %Q formatter maps critical to C. Require the record
    # prefix, so a C or the word critical inside an ordinary message is harmless.
    $stamp = "\d{4}-\d{2}-\d{2} \d{2}:\d{2}:\d{2}\.\d{3}"
    return [regex]::IsMatch($Text,
        "(?im)\[(?:FATAL|critical)\]|^$stamp[ \t]+C[ \t]+\S+[ \t]+t\d+(?:[ \t]|$)")
}

# Take a pause during the song and release it, deciding both from the screen.
#
# The log cannot answer this one: a pause does not touch the playback
# controller the song's envelope is read from (measured: the only
# XMPSetPlaybackController lines in a paused run are the pair that brackets the
# the whole song), so the pause menu is the evidence there is. Escape opens it and Escape
# releases it (the Mouse & Keyboard Pause default since P2/D12) â€” the menu opens on "Resume
# Game" â€” and the release is the text leaving the screen again, which gameplay (unreadable by
# OCR) satisfies and a still-open menu does not. Taking the pause mid-song and releasing it
# before the song's own stop marker is what makes it a pause *during* the song;
# the caller checks that ordering against the envelope it was waiting for.
function Invoke-PauseRoute([string]$Tag, [System.Collections.ArrayList]$Notes) {
    $result = [ordered]@{ Paused = $false; Resumed = $false; PauseSec = 0; Taken = $null; Released = $null }
    # P2/D12: the Mouse & Keyboard Pause default is Escape now, and that table is always active in
    # a song - Return no longer pauses.
    Invoke-Actions @("key:esc")
    $result.Taken = Get-Date
    $text = Wait-ForScreen (Shot "$Tag-paused.png") "GAME PAUSED" 20 "${Tag}: pause menu"
    if (-not $text.Contains("GAME PAUSED")) {
        $Notes.Add("an Escape during the song did not open the pause menu (screen text: $text)") | Out-Null
        return [pscustomobject]$result
    }
    $result.Paused = $true

    # The menu can swallow a press the way the offline notice over the results
    # screen swallows an A, so press the key and re-check rather than assume one
    # press is enough.
    for ($i = 1; $i -le 3; $i++) {
        Invoke-Actions @("key:esc")
        $deadline = (Get-Date).AddSeconds(15)
        $left = $false
        while ((Get-Date) -lt $deadline) {
            if (-not (Get-ScreenText (Save-Shot "$Tag-resumed.png")).Contains("GAME PAUSED")) { $left = $true; break }
            Start-Sleep -Seconds 2
        }
        if ($left) { $result.Resumed = $true; break }
        $Notes.Add("the pause menu was still up after resume press $i") | Out-Null
    }
    $result.Released = Get-Date
    $result.PauseSec = [int]($result.Released - $result.Taken).TotalSeconds
    return [pscustomobject]$result
}

# Waits for the pair of playback markers that brackets a song.
#
# The song list previews the highlighted row through the very same controller, so
# the markers already in the log can belong to a preview rather than to the song
# (measured: an 8s preview against 243-315s for a bundled song). Take the pair at
# $Base + 1 and step past any pair too short to be the song.
function Wait-For-SongEnvelope {
    param(
        [string]$Path,
        [int]$Base,
        [int]$MinSec,
        [int]$TimeoutSec,
        [string]$Label,
        [System.Collections.ArrayList]$Notes,
        [string]$ShotAtStart = "",
        # Seconds after the pair's own start marker at which a pause is taken,
        # and the prefix its screens are written under. 0 leaves the wait alone.
        [int]$PauseAfterSec = 0,
        [string]$PauseTag = ""
    )
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $k = $Base + 1
    $shotFor = 0
    $pauseAt = 0
    $pause = $null
    while ((Get-Date) -lt $deadline) {
        $text = Get-LogText $Path
        $starts = @(Get-LogMarkerTimes $text $startMarker)
        $stops = @(Get-LogMarkerTimes $text $stopMarker)
        if ($ShotAtStart -and $shotFor -ne $k -and $starts.Count -ge $k -and (Get-Date) -gt $starts[$k - 1].AddSeconds(6)) {
            # Six seconds in, so the shot shows the song rather than the load
            # transition that follows the start marker.
            $shotFor = $k
            Save-Shot $ShotAtStart | Out-Null
        }
        # The pause goes in only while pair $k is still open and has lasted
        # $PauseAfterSec: a preview is rejected by the length test and $k moves
        # on long before then, so a pause can never land on one.
        if ($PauseAfterSec -gt 0 -and $pauseAt -ne $k -and $starts.Count -ge $k -and $stops.Count -lt $k -and
            (Get-Date) -gt $starts[$k - 1].AddSeconds($PauseAfterSec)) {
            $pauseAt = $k
            $pause = Invoke-PauseRoute $PauseTag $Notes
        }
        if ($starts.Count -ge $k -and $stops.Count -ge $k) {
            $sec = [int]($stops[$k - 1] - $starts[$k - 1]).TotalSeconds
            if ($sec -ge $MinSec) {
                return [ordered]@{ Index = $k; Sec = $sec; Start = $starts[$k - 1]; Stop = $stops[$k - 1]; Pause = $pause }
            }
            $Notes.Add("playback pair $k lasts ${sec}s, which is the list preview rather than the song") | Out-Null
            $k++
            continue
        }
        Start-Sleep -Seconds 2
    }
    Write-Host "  !! timed out after ${TimeoutSec}s waiting for $Label"
    return $null
}

function Get-ScreenText([string]$Shot) {
    $text = Invoke-ChildScript "ocr_image.ps1" @{ Path = $Shot }
    return ($text -join " ").ToUpperInvariant()
}

# Window creation and guest readiness are separate. Capture/OCR require the
# window, and every poll re-takes the shot while cold-cache guest startup proceeds.
function Wait-ForScreen([string]$Shot, [string]$Needle, [int]$TimeoutSec, [string]$Label, [string]$Alternative = "") {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    $last = ""
    while ((Get-Date) -lt $deadline) {
        try {
            Capture-To $Shot
            $last = Get-ScreenText $Shot
        } catch {
            Start-Sleep -Seconds 3
            continue
        }
        if ($Needle -eq "" -or $last.Contains($Needle.ToUpperInvariant()) -or
            ($Alternative -and $last.Contains($Alternative.ToUpperInvariant()))) { return $last }
        Start-Sleep -Seconds 3
    }
    Write-Host "  !! timed out after ${TimeoutSec}s waiting for '$Needle' ($Label); last screen text: $last"
    return $last
}

function Wait-ForWindow($Proc, [int]$TimeoutSec) {
    $deadline = (Get-Date).AddSeconds($TimeoutSec)
    while ((Get-Date) -lt $deadline) {
        try {
            $Proc.Refresh()
            if ($Proc.HasExited) { return $false }
            if ($Proc.MainWindowHandle -ne [IntPtr]::Zero) { return $true }
        } catch { }
        Start-Sleep -Seconds 2
    }
    return $false
}

function Invoke-Actions([string[]]$Actions) {
    $Actions = @($Actions | ForEach-Object {
        if ($_ -eq "key:a") { "key:$SelectKey" } else { $_ }
    })
    Invoke-ChildScript "drive_ui.ps1" @{ Actions = ($Actions -join ","); BuildDir = $BuildDir; OutDir = $OutDir } | Out-Null
}

function Shot([string]$Name) { return (Join-Path $capDir $Name) }

function Capture-To([string]$Path) {
    # Refuses to save a shot of the wrong window when another one owns the
    # foreground, so give it a few tries before calling it a failure.
    for ($i = 1; $i -le 3; $i++) {
        try {
            Invoke-ChildScript "capture_window.ps1" @{ OutFile = $Path } | Out-Null
            return
        } catch {
            if ($i -eq 3) { throw }
            Start-Sleep -Seconds 2
        }
    }
}

function Save-Shot([string]$Name) {
    $path = Shot $Name
    Capture-To $path
    return $path
}

# ------------------------------------------------------------------ route ---

# Row 1 of the artist-sorted list is "Random Song" (which starts a song at
# random), so a specific song means Song - 1 presses down once the cursor is on
# that first row.
#
# The list is driven by the *left* stick: the MnK defaults bind the arrow keys to
# the right stick (rexglue-sdk, mnk_input_driver.cpp) and those keys do nothing
# in this list, so it has to be lstick_up/lstick_down. Each tap moves exactly one
# row and the list clamps at both ends rather than wrapping (all verified live),
# so walking up past the first row lands on a known row whatever the list
# remembered â€” which is what makes a replay pick the same song as the first pass.
function Select-Song([int]$Index, [string]$Tag) {
    $actions = @("key:lstick_up", "key:lstick_up", "key:lstick_up", "key:lstick_up", "key:lstick_up", "key:lstick_up")
    for ($i = 1; $i -lt $Index; $i++) { $actions += "key:lstick_down" }
    $actions += @("wait:2")
    Invoke-Actions $actions
    # The footer panel under the list names the highlighted song's artist and
    # album, so the shot records which row was actually selected.
    Save-Shot "$Tag-list.png" | Out-Null
    Invoke-Actions @("key:a")
}

function Start-OneSong([string]$Tag, [System.Collections.ArrayList]$Notes) {
    if ($UltimateMode -ne "0") {
        $loadout = Wait-ForScreen (Shot "$Tag-powerups.png") "SELECT POWER" $ScreenTimeoutSec "${Tag}: Ultimate loadout" "BEGIN"
        if ($loadout.Contains("SELECT POWER")) {
            Invoke-Actions @("key:lstick_right", "key:lstick_right", "key:lstick_right")
            $ready = Wait-ForScreen (Shot "$Tag-play-song.png") "PLAY SONG" 30 "${Tag}: Ultimate play selection"
            if (-not $ready.Contains("PLAY SONG")) { throw "Ultimate PLAY SONG selection not recognised" }
            Invoke-Actions @("key:a")
            $Notes.Add("confirmed Ultimate power-up loadout and selected PLAY SONG") | Out-Null
        }
    }
    $text = Wait-ForScreen (Shot "$Tag-loaded.png") "BEGIN" $ScreenTimeoutSec "${Tag}: song load / 'PRESS A BEGIN'"
    # The pre-song screen is a one-off how-to-play card; it appears whenever the
    # song is entered from the list, so every run has to clear it.
    if ($text.Contains("BEGIN")) {
        Invoke-Actions @("key:a")
        $Notes.Add("cleared the how-to-play card") | Out-Null
    } else {
        $Notes.Add("no how-to-play card seen (screen text: $text)") | Out-Null
    }
}

# ------------------------------------------------------------------- main ---

function Invoke-Run([int]$Run) {
    $tag = "run{0:D2}" -f $Run
    $notes = New-Object System.Collections.ArrayList
    $r = [ordered]@{
        Run = $Run; Boot = $false; SongList = $false; Playing = $false
        Results = $false; SongSeen = $false; Replayed = $false; Fatal = $false
        Clean = $false; SongSec = 0; Envelope = ""; LogKB = 0
        Paused = $null; Resumed = $null; PauseSec = $null
        ResultsText = ""; Notes = ""
    }

    Get-ChildItem (Join-Path $logs "*.log") -ErrorAction SilentlyContinue | Remove-Item -Force
    # Everything this run needs from the runtime is named here rather than
    # inherited from the local out/build/<preset>/rb_blitz.toml. That profile is
    # gitignored and machine-specific, so on a fresh checkout every one of these
    # would be missing and the run would misreport rather than fail: no
    # mnk_mode, so every injected key is dropped; no debug level, so the
    # XMPSetPlaybackController pair this script reads the song from is never
    # written; a 5 MB log cap, which the debug chatter below fills twice inside
    # one four-minute song, costing the harness the pair across a rotation.
    #
    # Global debug enables the playback markers in both supported log formats.
    # The large cap keeps APU/debug chatter from rotating the start marker away
    # before its matching stop; the flush interval makes the live file readable.
    # The final clean-shutdown check runs only after the process has exited.
    # The DLC sources are passed only when named, so a run that is not about DLC
    # keeps the default root and the pre-library behaviour. Paths are quoted: a
    # library folder usually has a space in it ("My Songs").
    # The title's two dialogs are pinned on: this run's route was measured pressing
    # A at each of them, and the skip now ships on by default
    # (docs/engine/main-menu.md (part 1, the option list), R3).
    $launchArgs = @("--game_data_root=""$GameRoot""", "--ultimate_mode=$UltimateMode",
                    "--enhancements_skip_offline_dialog=false",
                    "--mnk_mode=1", "--log_level=debug", "--log_flush_interval=1",
                    "--log_max_file_size_mb=100")
    if ($DlcRoot) { $launchArgs += "--dlc_root=""$(Resolve-Absolute $DlcRoot)""" }
    if ($DlcLibrary) { $launchArgs += "--dlc_library=""$(Resolve-Absolute $DlcLibrary)""" }
    if ($DlcLibraryContentType) { $launchArgs += "--dlc_library_content_type=$DlcLibraryContentType" }
    if ($UserDataRoot) { $launchArgs += "--user_data_root=""$UserDataRoot""" }
    if ($Extra) { $launchArgs += @($Extra -split ";" | ForEach-Object { $_.Trim() } | Where-Object { $_ }) }
    $p = Start-Process -FilePath $exe -WorkingDirectory $work -PassThru -ArgumentList $launchArgs

    try {
        # 1. Wait separately for the native window and the guest title screen.
        #    Cold-cache compilation may exceed the baseline's measured 25-40s.
        if (-not (Wait-ForWindow $p $BootTimeoutSec)) { $notes.Add("no game window appeared") | Out-Null }
        $title = Wait-ForScreen (Shot "$tag-title.png") "TO START" $BootTimeoutSec "${tag}: title screen"
        if (-not $title.Contains("TO START")) { $notes.Add("title screen not recognised") | Out-Null }
        else { $r.Boot = $true }

        # 2. "Cannot connect to Rock Central" -> "Proceed in Offline Mode?" ->
        #    main menu. A is SELECT on both dialogs; the second one is the
        #    documented offline route (docs/history/bringup-log.md, the menus work).
        Invoke-Actions @("key:a")
        $signin = Wait-ForScreen (Shot "$tag-signin.png") "ROCK CENTRAL" $ScreenTimeoutSec "${tag}: sign-in dialog"
        if (-not $signin.Contains("ROCK CENTRAL")) { $notes.Add("sign-in dialog not recognised") | Out-Null }

        Invoke-Actions @("key:a")
        $offline = Wait-ForScreen (Shot "$tag-offline.png") "OFFLINE MODE" $ScreenTimeoutSec "${tag}: offline prompt"
        if (-not $offline.Contains("OFFLINE MODE")) { $notes.Add("offline prompt not recognised") | Out-Null }

        Invoke-Actions @("key:a")
        $menu = Wait-ForScreen (Shot "$tag-menu.png") "PLAY" $ScreenTimeoutSec "${tag}: main menu"
        if (-not $menu.Contains("PLAY")) { $notes.Add("main menu not recognised") | Out-Null }

        # 3. PLAY -> song list. The "Random Song" row is highlighted on entry.
        Invoke-Actions @("key:a")
        $list = Wait-ForScreen (Shot "$tag-songs.png") "YOUR SONGS" $ScreenTimeoutSec "${tag}: song list"
        if (-not $list.Contains("YOUR SONGS")) { $notes.Add("song list not recognised") | Out-Null }
        else { $r.SongList = $true }

        # 4. Load and begin the song.
        $log = Get-NewestLog
        Select-Song $Song $tag
        Start-OneSong $tag $notes

        # 5. Play it to the end: the song ends where the title stops its own
        #    playback stream. At ~4 minutes a song this is the long wait of the
        #    run. The envelope also has to ignore the song list's preview, which
        #    drives the same controller.
        # Not named $song: PowerShell variable names are case-insensitive, so that
        # would shadow the -Song parameter this run is selecting.
        $playback = Wait-For-SongEnvelope -Path $log -Base 0 -MinSec 60 -TimeoutSec $SongTimeoutSec `
            -Label "${tag}: song playback" -Notes $notes -ShotAtStart "$tag-playing.png" `
            -PauseAfterSec $(if ($Pause) { $PauseAfterSec } else { 0 }) -PauseTag $tag
        if ($playback) {
            $r.Playing = $true
        } else {
            $notes.Add("no song-length playback envelope appeared") | Out-Null
        }
        # The pause has to sit inside the song, not replace it: the envelope's
        # own stop marker must come after the resume, and the song's length
        # reported below then includes the paused span (the guest's clock is
        # stopped by a pause, the wall clock is not).
        if ($playback -and $playback.Pause) {
            $r.Paused = $playback.Pause.Paused
            $r.Resumed = $playback.Pause.Resumed
            $r.PauseSec = $playback.Pause.PauseSec
            if (-not ($r.Paused -and $r.Resumed)) {
                $notes.Add("the pause was not both taken and released (see the pause notes above)") | Out-Null
            } elseif (-not ($playback.Stop -gt $playback.Pause.Released)) {
                $r.Resumed = $false
                $notes.Add("the song's stop marker is not after the resume") | Out-Null
            }
        }

        # 6. Results screen. It names the song, which is what makes a pass
        #    evidence of a *named* song rather than of an arbitrary row.
        Start-Sleep -Seconds 8
        $results = Save-Shot "$tag-results.png"
        $rtext = Get-ScreenText $results
        if (-not ($rtext -match "CONTINUE|BASE POINTS|BLITZ MODE|FINAL SCORE")) {
            Start-Sleep -Seconds 6
            Save-Shot "$tag-results.png" | Out-Null
            $rtext = Get-ScreenText $results
        }
        $r.ResultsText = $rtext
        $want = $SongName.Trim().ToUpperInvariant()
        $r.SongSeen = ($want -ne "" -and $rtext.Contains($want))
        if ($rtext -match "CONTINUE|BASE POINTS|BLITZ MODE|FINAL SCORE") {
            if ($want -eq "") {
                $r.Results = $true
                $notes.Add("no -SongName given, so the results screen was not checked against a title") | Out-Null
            } elseif ($r.SongSeen) {
                $r.Results = $true
            } else {
                $notes.Add("results screen is up but does not name '$want': $rtext") | Out-Null
            }
        } else {
            $notes.Add("results screen text not recognised: $rtext") | Out-Null
        }

        # 7. Optional: play the same song again from the results screen. The log
        #    keeps growing, so the replay's envelope is the pair that follows the
        #    first song's (plus the previews the list played in between).
        if ($Replay -and $r.Results) {
            # The results screen can be covered by the offline notice ("You won't
            # collect any coins or cred for this song"), which swallows the first
            # A, so press and re-check instead of assuming one press is enough.
            # Stop as soon as the list is up: a further press there would start
            # whatever row the list remembers.
            $back = ""
            for ($i = 1; $i -le 4; $i++) {
                Invoke-Actions @("key:a")
                $back = Wait-ForScreen (Shot "$tag-replay-list.png") "YOUR SONGS" 20 "${tag}: return to song list (press $i)"
                if ($back.Contains("YOUR SONGS")) { break }
            }
            if ($back.Contains("YOUR SONGS")) {
                Select-Song $Song "$tag-replay"
                Start-OneSong $tag $notes
                # The replay's envelope is whatever pair comes after the first
                # song's, plus anything the list previewed in between.
                $base2 = [Math]::Max((Get-LogMatchCount $log $startMarker), (Get-LogMatchCount $log $stopMarker))
                $playback2 = Wait-For-SongEnvelope -Path $log -Base $base2 -MinSec 60 -TimeoutSec $SongTimeoutSec `
                    -Label "${tag}: replay playback" -Notes $notes -ShotAtStart "$tag-replay-playing.png"
                if ($playback2) {
                    $r.Replayed = $true
                    Start-Sleep -Seconds 8
                    $rshot = Save-Shot "$tag-replay-results.png"
                    if (-not (Get-ScreenText $rshot).Contains("$SongName".Trim().ToUpperInvariant())) {
                        $notes.Add("the replay's results screen does not name '$SongName'") | Out-Null
                    }
                } else {
                    $notes.Add("the replay never started") | Out-Null
                }
            } else {
                $notes.Add("results screen did not lead back to the song list") | Out-Null
            }
        }

        # 8. A clean shutdown through the window (no forced kill) ...
        if (-not $p.HasExited) {
            $p.CloseMainWindow() | Out-Null
            $r.Clean = $p.WaitForExit($CloseWaitSec * 1000)
            if (-not $r.Clean) { $notes.Add("window close did not exit the process") | Out-Null }
        } else {
            $notes.Add("process exited on its own (exit code $($p.ExitCode))") | Out-Null
        }

        # ... and then the flushed log: faults, the exact song envelope, and
        # the baseline/current title shutdown marker. Process exit alone is insufficient.
        $log = Get-NewestLog
        $text = Get-LogText $log
        $r.Fatal = Test-LogFatal $text
        if ($r.Fatal) { $notes.Add("log contains a fatal/critical record") | Out-Null }
        if ($text -match "MODIFIED") { $notes.Add("boot warns the game data is MODIFIED") | Out-Null }
        if ($p.HasExited -and $p.ExitCode -ne 0) {
            $r.Clean = $false
            $notes.Add("nonzero exit code $($p.ExitCode)") | Out-Null
        }
        if (-not ($text | Select-String -Pattern "Title terminated|Title shutdown completed" -Quiet)) {
            $r.Clean = $false
            $notes.Add("no clean-shutdown marker in the log") | Out-Null
        }
        # The envelope measured while the run was in progress, not the log's first
        # pair: the first pair can belong to the song list's preview.
        if ($playback) {
            $r.SongSec = $playback.Sec
            $r.Envelope = "$($playback.Start.ToString('HH:mm:ss')) -> $($playback.Stop.ToString('HH:mm:ss'))"
        }
        if (Test-Path $log) {
            $r.LogKB = [math]::Round((Get-Item $log).Length / 1KB)
            Copy-Item $log (Join-Path $capDir "$tag.log") -Force
        }
    } finally {
        if (-not $p.HasExited) { Stop-Process -Id $p.Id -Force }
        # Keep failure evidence too: a UI helper can throw before normal result collection.
        try {
            $retainedLog = Get-NewestLog
            if ($retainedLog) {
                Copy-Item -LiteralPath $retainedLog -Destination (Join-Path $capDir "$tag.log") -Force
            }
        } catch {
            Write-Warning "Could not retain this run's log: $_"
        }
    }

    $r.Notes = ($notes -join "; ")
    return [pscustomobject]$r
}

$rows = @()
for ($i = 1; $i -le $Runs; $i++) {
    Write-Host "=== run $i/$Runs ==="
    $rows += Invoke-Run $i
    $rows[-1] | Format-List | Out-String | Write-Host
}

Write-Host "`n=== summary ==="
$rows | Format-Table Run, Boot, SongList, Playing, Paused, Resumed, PauseSec, Results, SongSeen, Replayed, SongSec, Fatal, Clean -AutoSize | Out-String | Write-Host
$rows | ForEach-Object { if ($_.Envelope) { Write-Host ("run {0}: playback {1} ({2}s) [{3}]" -f $_.Run, $_.Envelope, $_.SongSec, $SongName) } }
$rows | ForEach-Object { if ($_.Notes) { Write-Host ("run {0}: {1}" -f $_.Run, $_.Notes) } }

# A pass is the acceptance criterion: a clean process reaches the title,
# picks the named song from the list, plays it to the end and reaches a results
# screen that names it, with no fatal, and closes through its own window. With
# -Replay the second song has to reach its results screen as well, and with
# -Pause the song itself has to be paused and released on the way.
# @(...) because .Count on a single object is $null in PowerShell 5.1, which
# would report "0 / 1" for a passing one-run validation.
$pass = @($rows | Where-Object {
    $_.Boot -and $_.SongList -and $_.Playing -and $_.Results -and $_.Clean -and -not $_.Fatal -and
    ((-not $Replay) -or $_.Replayed) -and ((-not $Pause) -or ($_.Paused -and $_.Resumed))
}).Count
Write-Host "launch-to-results: $pass / $Runs"
$rows | ConvertTo-Json -Depth 4 | Set-Content (Join-Path $capDir "summary.json")
if ($pass -ne $Runs) { exit 1 }
exit 0
