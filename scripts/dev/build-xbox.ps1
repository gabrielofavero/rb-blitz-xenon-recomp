#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidateSet('Importer', 'Bundled')]
    [string]$Mode = 'Importer',
    [switch]$Bundled,
    [ValidatePattern('^10\.0\.\d+\.\d+$')]
    [string]$SdkVersion = '10.0.26100.0',
    [string]$VCLibs,
    [ValidatePattern('^[0-9A-Fa-f]{40}$')]
    [string]$SigningThumbprint,
    [string]$GameDir,
    [string]$ConsoleIp = 'xbox',
    [switch]$DeployOnly,
    [switch]$NoDeploy,
    [switch]$Help
)

$ErrorActionPreference = 'Stop'
if ($Help) {
    Write-Output 'build-xbox [--bundled] [-Mode Importer|Bundled] [-ConsoleIp HOST] [-DeployOnly | -NoDeploy] [-SdkVersion VERSION] [-VCLibs PATH] [-SigningThumbprint THUMBPRINT] [-GameDir PATH]'
    return
}
$notify = Join-Path $PSScriptRoot '../send-ntfy.ps1'
$rbBlitzBuildInProgress = -not $DeployOnly
trap {
    if ($rbBlitzBuildInProgress) {
        & $notify -Title 'Xbox build failed' `
            -Message 'Rock Band Blitz Xbox build failed. See the build output for details.'
    }
    break
}
if ($Bundled) {
    if ($PSBoundParameters.ContainsKey('Mode') -and $Mode -ne 'Bundled') {
        throw 'Bundled conflicts with -Mode Importer.'
    }
    $Mode = 'Bundled'
}
if ($GameDir -and $Mode -ne 'Bundled') { throw 'Specify --bundled or -Mode Bundled to supply -GameDir.' }
if ($DeployOnly -and $NoDeploy) { throw '-DeployOnly conflicts with -NoDeploy.' }
if ($DeployOnly -and ($GameDir -or $SigningThumbprint)) {
    throw '-DeployOnly uses the existing signed package. Omit -GameDir and -SigningThumbprint.'
}
$xboxInstaller = Join-Path $PSScriptRoot '../../installer/xbox'
$deployArgs = @{ Mode = $Mode; ConsoleIp = $ConsoleIp }
if ($DeployOnly -and $VCLibs) { $deployArgs.VCLibs = $VCLibs }
$packageResult = @{}
$packageArgs = @{ Mode = $Mode; SdkVersion = $SdkVersion; Result = $packageResult }
if (-not $NoDeploy) { $packageArgs.DevelopmentConsole = $ConsoleIp }
foreach ($name in @('VCLibs', 'SigningThumbprint', 'GameDir')) {
    if ($PSBoundParameters.ContainsKey($name)) { $packageArgs[$name] = $PSBoundParameters[$name] }
}

if (-not $DeployOnly) {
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

    # LLVM supplies clang, clang++, lld-link and llvm-readobj; vcvarsall does not
    # add it, so a shell that has not put LLVM on PATH would fail to configure.
    if (-not (Get-Command clang.exe -ErrorAction SilentlyContinue)) {
        $llvmRoots = @(
            $(if ($env:LLVM_HOME) { $env:LLVM_HOME }),
            $(if ($env:LOCALAPPDATA) { Join-Path $env:LOCALAPPDATA 'Programs\LLVM' }),
            $(if (${env:ProgramFiles}) { Join-Path ${env:ProgramFiles} 'LLVM' }),
            $(if (${env:ProgramFiles(x86)}) { Join-Path ${env:ProgramFiles(x86)} 'LLVM' })
        ) | Where-Object { $_ }
        $llvmBin = $llvmRoots | ForEach-Object { Join-Path $_ 'bin' } |
            Where-Object { Test-Path -LiteralPath (Join-Path $_ 'clang.exe') } | Select-Object -First 1
        if (-not $llvmBin) {
            throw 'LLVM (clang, clang++, lld-link) was not found on PATH or in a standard install directory.'
        }
        $env:PATH = "$llvmBin;$env:PATH"
    }
    $vcvars = (Get-Item -LiteralPath (Join-Path $vs 'VC/Auxiliary/Build/vcvarsall.bat')).FullName
}

$preset = 'xbox-uwp-amd64-release'
$buildDir = Join-Path $PSScriptRoot "../../out/build/$preset"
$buildDir = [IO.Path]::GetFullPath($buildDir)

function Wait-XboxBuildTree {
    $previousOwner = $null
    while ($busy = Get-BuildTreeUser -Preset $preset -BuildDir $buildDir) {
        if ($busy.ProcessId -ne $previousOwner) {
            Write-Host "Waiting for $($busy.Name) (pid $($busy.ProcessId)) to release the Xbox build tree. Press Ctrl+C to cancel this wait."
            $previousOwner = $busy.ProcessId
        }
        Start-Sleep -Seconds 2
    }
}

# Serialize builds through packaging and deployment. Closing the file handle
# releases the lock even if PowerShell exits during the build.
$lockPath = "$buildDir.lock"
[IO.Directory]::CreateDirectory((Split-Path -Parent $lockPath)) | Out-Null
$buildLock = $null
try {
    $waitingForLock = $false
    while (-not $buildLock) {
        try {
            $buildLock = [IO.File]::Open($lockPath, [IO.FileMode]::OpenOrCreate, [IO.FileAccess]::ReadWrite, [IO.FileShare]::None)
        } catch [IO.IOException] {
            # Retry only ERROR_SHARING_VIOLATION, which indicates an open handle.
            if (($_.Exception.GetBaseException().HResult -band 0xffff) -ne 32) { throw }
            if (-not $waitingForLock) {
                Write-Host 'Waiting for another build-xbox invocation to finish. Press Ctrl+C to cancel this wait.'
                $waitingForLock = $true
            }
            Start-Sleep -Seconds 2
        }
    }

    if ($DeployOnly) {
        & (Join-Path $xboxInstaller 'deploy-portal.ps1') @deployArgs
        return
    }
    Push-Location $Global:RbBlitzRoot
    try {
        Wait-XboxBuildTree
        # Build desktop generators before initializing the Store toolchain in a child shell.
        Build-Blitz -ErrorAction Stop --target rexglue rb_blitz_fingerprint rb_blitz_toolchain rb_blitz_controller_schemes rb_blitz_native_embed_config
        Wait-XboxBuildTree
        & cmd.exe /d /c ('call "{0}" x64 store {1} && cmake --preset {2} && cmake --build --preset {2} --target rb_blitz' -f $vcvars, $SdkVersion, $preset)
        if ($LASTEXITCODE -ne 0) { throw "Xbox UWP build failed (exit $LASTEXITCODE)." }

        & (Join-Path $xboxInstaller 'package.ps1') @packageArgs
        $rbBlitzBuildInProgress = $false
        & $notify -Title 'Xbox build completed' `
            -Message "Built Rock Band Blitz version $($packageResult.Version) for Xbox. Package: $($packageResult.Path)"
        if (-not $NoDeploy) {
            & (Join-Path $xboxInstaller 'deploy-portal.ps1') @deployArgs
        }
    } finally {
        Pop-Location
    }
} finally {
    if ($buildLock) { $buildLock.Dispose() }
}
