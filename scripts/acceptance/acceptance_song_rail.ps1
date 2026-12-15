# Attach to the prepared song list described in song_rail_coverage.json.
param(
    [Parameter(Mandatory = $true)][int]$ProcessId,
    [Parameter(Mandatory = $true)][string]$LogPath,
    [Parameter(Mandatory = $true)][string]$OutDir,
    [Parameter(Mandatory = $true)][ValidateSet('Artist', 'Title', 'Genre', 'Source', 'Stars', 'Difficulty', 'Disabled')]
    [string]$Case,
    [Parameter(Mandatory = $true)][ValidatePattern('^\d*\.?\d+:\d*\.?\d+:\d*\.?\d+:\d*\.?\d+$')]
    [string]$Drag,
    [string]$ExpectedSection
)

$ErrorActionPreference = 'Stop'
if ($Case -ne 'Disabled' -and !$ExpectedSection) { throw 'Supply the expected section from the fixture.' }
$game = Get-Process -Id $ProcessId
if ($game.ProcessName -ne 'rb_blitz') { throw "$ProcessId is not an rb_blitz process." }
$log = (Resolve-Path -LiteralPath $LogPath).Path
if (Test-Path -LiteralPath $OutDir) { throw 'Use a fresh evidence directory.' }
$evidence = (New-Item -ItemType Directory -Path $OutDir).FullName
$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$driveOut = [IO.Path]::GetRelativePath($repo, $evidence)
$diagnostics = Join-Path (Split-Path $PSScriptRoot -Parent) 'diagnostics'
$start = ([string](Get-Content -LiteralPath $log -Raw)).Length
& (Join-Path $diagnostics 'drive_ui.ps1') -Actions @("drag:${Drag}:held.png", 'wait:1') `
    -ProcessId $ProcessId -OutDir $driveOut
$game.Refresh()
if ($game.HasExited) { throw 'The fixture exited during the drag.' }
& (Join-Path $diagnostics 'capture_window.ps1') -OutFile (Join-Path $evidence 'released.png') `
    -ProcessId $ProcessId -ClientArea | Out-Null
foreach ($name in @('held.png', 'released.png')) {
    if (!(Test-Path -LiteralPath (Join-Path $evidence $name))) { throw "Missing screenshot $name." }
}
$latest = [string](Get-Content -LiteralPath $log -Raw)
if ($latest.Length -lt $start) { throw 'The fixture log rotated during the drag.' }
$delta = $latest.Substring($start)
$delta | Set-Content -LiteralPath (Join-Path $evidence 'drag.log')
if ($delta -notmatch 'native_mouse: gutter press .*armed=true') { throw 'The song list did not arm the rail drag.' }
$previews = [regex]::Matches($delta, "(?m)native_mouse: song rail preview row=\d+ section='(.*)'\r?$")
if ($Case -eq 'Disabled') {
    if ($previews.Count) { throw 'A bubble drew with Scrollbar Shortcuts off.' }
} elseif (!$previews.Count -or $previews[$previews.Count - 1].Groups[1].Value -cne $ExpectedSection) {
    throw "The last preview did not match '$ExpectedSection'. See drag.log and held.png."
}
