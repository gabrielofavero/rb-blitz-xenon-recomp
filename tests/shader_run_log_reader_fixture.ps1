param(
    [Parameter(Mandatory = $true)][string]$RoutePath,
    [Parameter(Mandatory = $true)][string]$LogPath
)

$ErrorActionPreference = 'Stop'
$parseErrors = $null
$route = [Management.Automation.Language.Parser]::ParseFile($RoutePath, [ref]$null, [ref]$parseErrors)
if ($parseErrors) { throw ($parseErrors -join "`n") }
$functions = $route.FindAll({
    param($node)
    $node -is [Management.Automation.Language.FunctionDefinitionAst] -and
        $node.Name -in @('Read-RunLog', 'Read-Trace')
}, $false)
. ([scriptblock]::Create(($functions | ForEach-Object { $_.Extent.Text }) -join "`n"))

$game = [pscustomobject]@{ HasExited = $false }
$game | Add-Member -MemberType ScriptMethod -Name Refresh -Value {}
$utf8 = [Text.UTF8Encoding]::new($false)
$script:routeLog = $null

function Append-Byte([byte]$Value) {
    $stream = [IO.File]::Open($LogPath, [IO.FileMode]::Append)
    try { $stream.WriteByte($Value) } finally { $stream.Dispose() }
}

[IO.File]::WriteAllText($LogPath, "ultimate: payload fixture, patches 0x7`n", $utf8)
$null = Read-RunLog
[IO.File]::AppendAllText($LogPath, 'input: diagnostic pad serial 2 buttons 0x1000', $utf8)
if ((Read-RunLog) -match 'diagnostic pad') { throw 'A partial pad record was consumed.' }
[IO.File]::AppendAllText($LogPath, "`nshader_trace: ui_context=screen/panel-", $utf8)
Append-Byte 0xc3
$compact = Read-RunLog
if ($compact -notmatch 'diagnostic pad serial 2 buttons 0x1000' -or $compact -match 'ui_context=') {
    throw 'The reader must retain the complete acknowledgment and wait for the partial state.'
}
Append-Byte 0xa9
[IO.File]::AppendAllText($LogPath, "/button/stable t_us=42`n", $utf8)
$state = Read-Trace 'shader_trace: ui_context=screen/panel-[^/]+/button/stable' 40 -Current
if (-not $state -or $state.Groups['time'].Value -ne '42' -or -not $state.Value.Contains([char]0xe9)) {
    throw 'The split UTF-8 state was not reconstructed.'
}

$noise = "gpu_timing: backend=vulkan frame=6 submission=42 scope=resolve duration_ns=9`n" * 2000
[IO.File]::AppendAllText($LogPath, $noise + "framerate_probe: song_clock_samples=60 song_clock_raw=45000`n", $utf8)
$compact = Read-RunLog
if ($compact -match 'gpu_timing:' -or $compact -notmatch 'song_clock_raw=45000' -or $compact -notmatch 't_us=42') {
    throw 'Telemetry noise displaced route state or the latest song-clock sample.'
}

[IO.File]::Move($LogPath, "$LogPath.1")
if ((Read-RunLog) -cne $compact) { throw 'A missing active file discarded complete records.' }
[IO.File]::WriteAllText($LogPath, "shader_trace: phase=menu previous=title t_us=45`n", $utf8)
$rotated = Read-RunLog
if ($rotated -match 't_us=42|song_clock_raw=' -or $rotated -notmatch 't_us=45' -or $rotated -notmatch 'ultimate: payload') {
    throw 'Rotation must reset route state and retain boot evidence for the same process.'
}

[IO.File]::WriteAllText($LogPath, $noise + "shader_trace: phase=active_song previous=menu t_us=47`n", $utf8)
$regrown = Read-RunLog
if ($regrown -match 't_us=45' -or $regrown -notmatch 't_us=47') {
    throw 'The reader missed a truncation that had already grown beyond its previous offset.'
}
