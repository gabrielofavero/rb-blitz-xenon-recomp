#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidateSet('Importer', 'Bundled')]
    [string]$Mode = 'Importer',
    [ValidatePattern('^10\.0\.\d+\.\d+$')]
    [string]$SdkVersion = '10.0.26100.0',
    [string]$VCLibs,
    [ValidatePattern('^[0-9A-Fa-f]{40}$')]
    [string]$SigningThumbprint,
    [string]$GameDir,
    [switch]$Help
)

$ErrorActionPreference = 'Stop'
if ($Help) {
    Write-Output 'build-xbox [-Mode Importer|Bundled] [-SdkVersion VERSION] [-VCLibs PATH] [-SigningThumbprint THUMBPRINT] [-GameDir PATH]'
    return
}
if ($GameDir -and $Mode -ne 'Bundled') { throw 'Specify -Mode Bundled to supply -GameDir.' }
$packageArgs = @{ Mode = $Mode; SdkVersion = $SdkVersion }
foreach ($name in @('VCLibs', 'SigningThumbprint', 'GameDir')) {
    if ($PSBoundParameters.ContainsKey($name)) { $packageArgs[$name] = $PSBoundParameters[$name] }
}

. "$PSScriptRoot/dev-windows.ps1"
if ($Global:RbBlitzPreset -ne 'win-amd64-release') {
    throw 'Xbox builds require the native Windows x64 host tools.'
}

$vs = $env:VSINSTALLDIR
if (-not $vs) {
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $vs = & $vswhere -latest -products '*' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
    if ($LASTEXITCODE -ne 0 -or -not $vs) { throw 'Visual Studio x64 C++ Build Tools were not found.' }
}
$vcvars = (Get-Item -LiteralPath (Join-Path $vs 'VC/Auxiliary/Build/vcvarsall.bat')).FullName
$preset = 'xbox-uwp-amd64-release'
$buildDir = Join-Path $Global:RbBlitzRoot "out/build/$preset"
$busy = Get-BuildTreeUser -Preset $preset -BuildDir $buildDir
if ($busy) { throw "The Xbox build tree is already in use (pid $($busy.ProcessId))." }

Push-Location $Global:RbBlitzRoot
try {
    # Build desktop generators before initializing the Store toolchain in a child shell.
    Build-Blitz -ErrorAction Stop --target rexglue rb_blitz_fingerprint rb_blitz_toolchain rb_blitz_controller_schemes rb_blitz_native_embed_config
    & cmd.exe /d /c ('call "{0}" x64 store {1} && cmake --preset {2} && cmake --build --preset {2} --target rb_blitz' -f $vcvars, $SdkVersion, $preset)
    if ($LASTEXITCODE -ne 0) { throw "Xbox UWP build failed (exit $LASTEXITCODE)." }

    & (Join-Path $Global:RbBlitzRoot 'installer/xbox/package.ps1') @packageArgs
} finally {
    Pop-Location
}
