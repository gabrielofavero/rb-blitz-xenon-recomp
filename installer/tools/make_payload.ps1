<#
.SYNOPSIS
Snapshots the recompiled build into installer/out/payload, with a manifest.

.DESCRIPTION
The installer places exactly the files of the recompiled build that the game
needs to run: the game's executable, the configured SDK module DLLs the
game loads, the Microsoft Visual C++ runtime DLLs the binaries import, and the
reviewable locator/recipe catalogue also embedded in rb_blitz.exe. The native
extractor uses the owner's installed assets; no Python or shader/native cache
files are copied from the developer machine.
Nothing else is quoted from the build tree - in particular rb_blitz.toml is a
developer profile, not a shipped file, and the *.pdb / *d.dll files there belong
to a debug build.

The list below is not a guess: the C++ runtime DLLs are the ones llvm-readobj
reports as imports of the binaries, and the script re-derives that from the
binaries it copies, so a build that starts needing another DLL fails here instead
of on the user's machine.

The snapshot is written as payload-manifest.toml, in the same fingerprint format
config/game_fingerprints.toml uses, because that is what the native helper reads
back (see src/install.cpp VerifyPayloadTree).

.PARAMETER SourceDir
Build tree to snapshot. Defaults to out\build\win-amd64-release in this checkout.

.PARAMETER PayloadDir
Where to write the snapshot. Defaults to installer\out\payload.

.PARAMETER CrtDir
Directory holding the app-local Microsoft Visual C++ runtime DLLs. Defaults to
the newest one installed with Visual Studio. The Installer/onecore variants of
that directory contain a different DLL set and must not be used.

.PARAMETER Version
Version recorded in the manifest. Defaults to [installer] version in
config/pins.toml.

.PARAMETER Commit
The commit the snapshotted build is from, recorded in the manifest's [payload]
table so a snapshot can say which sources it came from. Optional: build.ps1
passes the one it resolved, a hand-run snapshot records nothing.

.PARAMETER Zip
Also write installer\out\payload.zip, the release asset that build.ps1
-PayloadUrl downloads. The manifest sits at the archive root, which is where the
helper expects it.

.PARAMETER Clean
Empty the payload directory first, so files this script no longer copies cannot
survive from an earlier run.

.EXAMPLE
powershell -ExecutionPolicy Bypass -File installer\tools\make_payload.ps1 -Clean -Zip
#>
[CmdletBinding()]
param(
    [string] $SourceDir,
    [string] $PayloadDir,
    [string] $CrtDir,
    [string] $Version,
    [string] $Commit,
    [string] $ZipPath,
    [string] $VulkanLoaderDir,
    [ValidateSet('amd64', 'arm64')]
    [string] $Architecture = 'amd64',
    [switch] $Zip,
    [switch] $Clean,
    [switch] $SkipDependencyCheck,
    [switch] $AllowMissingVulkanLoader
)

Set-StrictMode -Version Latest
$ErrorActionPreference = 'Stop'

# Get-PayloadBackends and the manifest readers are shared with build.ps1, which decides
# whether an existing snapshot may be reused; see that file for why the provenance matters.
. (Join-Path $PSScriptRoot 'payload_provenance.ps1')
. (Join-Path $PSScriptRoot 'preparation_payload.ps1')

$installerDir = Split-Path -Parent $PSScriptRoot
$repoRoot = Split-Path -Parent $installerDir
$feedValidator = Join-Path $repoRoot 'scripts/messages/check_feed.mjs'

if (-not $SourceDir) { $SourceDir = Join-Path $repoRoot 'out\build\win-amd64-release' }
if (-not $PayloadDir) { $PayloadDir = Join-Path $installerDir 'out\payload' }
if (-not $ZipPath) { $ZipPath = Join-Path $installerDir 'out\payload.zip' }

function Get-PinsVersion {
    param([string] $Path)
    if (-not (Test-Path -LiteralPath $Path)) { return '' }
    $section = ''
    foreach ($line in Get-Content -LiteralPath $Path) {
        $trimmed = $line.Trim()
        if ($trimmed -match '^\[(.+)\]$') { $section = $Matches[1]; continue }
        if ($section -ne 'installer') { continue }
        if ($trimmed -match '^version\s*=\s*"([^"]*)"') { return $Matches[1] }
    }
    return ''
}

function Get-DefaultCrtDir {
    $crtArch = if ($Architecture -eq 'arm64') { 'arm64' } else { 'x64' }
    if ($env:VCToolsRedistDir) {
        $candidate = Join-Path $env:VCToolsRedistDir "$crtArch\Microsoft.VC143.CRT"
        if (Test-Path -LiteralPath (Join-Path $candidate 'vcruntime140.dll')) { return $candidate }
    }
    $patterns = @(
        "C:\Program Files (x86)\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\$crtArch\Microsoft.VC143.CRT",
        "C:\Program Files\Microsoft Visual Studio\2022\*\VC\Redist\MSVC\*\$crtArch\Microsoft.VC143.CRT"
    )
    $found = @()
    foreach ($pattern in $patterns) {
        $found += Get-ChildItem -Path $pattern -Directory -ErrorAction SilentlyContinue
    }
    if ($found.Count -eq 0) { return '' }
    # Newest toolset wins; the directory name is the redist version.
    return ($found | Sort-Object -Property Name -Descending | Select-Object -First 1).FullName
}

function Get-PeImports {
    param([string] $Path, [string] $Reader)
    $imports = New-Object System.Collections.Generic.HashSet[string]
    $output = & $Reader --coff-imports $Path 2>$null
    foreach ($line in $output) {
        if ($line -match 'Name:\s+([^\s]+\.dll)\s*$') {
            [void] $imports.Add($Matches[1].ToLowerInvariant())
        }
    }
    return $imports
}

# The Khronos Vulkan loader the payload ships. The SDK opens it with LoadLibrary (it is never an
# import), so nothing else in the snapshot would reveal its absence, and a machine with a GPU but
# no loader would offer Vulkan and then fail inside presentation setup. Its own home is the GPU
# driver, but the payload carries a copy so the install is self-contained; the file is the Khronos
# loader (Apache-2.0), which is why a LunarG SDK copy - the official redistributable - is preferred
# over the one a driver dropped in System32. `-VulkanLoaderDir` pins the source; the payload's copy
# wins at load time because Windows searches the application directory before System32.
function Get-VulkanLoaderDir {
    param([string] $Explicit)
    if ($Explicit) {
        if (Test-Path -LiteralPath (Join-Path $Explicit 'vulkan-1.dll')) { return $Explicit }
        throw "-VulkanLoaderDir was given but $Explicit\vulkan-1.dll does not exist."
    }
    # Prefer the native system loader on ARM64 when no staged loader is available.
    if ($Architecture -eq 'amd64' -and $env:VULKAN_SDK) {
        $candidate = Join-Path $env:VULKAN_SDK 'Bin'
        if (Test-Path -LiteralPath (Join-Path $candidate 'vulkan-1.dll')) { return $candidate }
    }
    $sdkDirs = if ($Architecture -eq 'amd64') {
        Get-ChildItem -Path 'C:\VulkanSDK\*\Bin' -Directory -ErrorAction SilentlyContinue
    }
    foreach ($dir in ($sdkDirs | Sort-Object -Property FullName -Descending)) {
        if (Test-Path -LiteralPath (Join-Path $dir.FullName 'vulkan-1.dll')) { return $dir.FullName }
    }
    $systemDir = Join-Path $env:WINDIR 'System32'
    if (Test-Path -LiteralPath (Join-Path $systemDir 'vulkan-1.dll')) { return $systemDir }
    return ''
}

if (-not (Test-Path -LiteralPath $SourceDir)) {
    throw "build tree not found: $SourceDir. Build it first (see docs/tech-guides/build-and-run.md)."
}
if (-not $Version) { $Version = Get-PinsVersion (Join-Path $installerDir 'config\pins.toml') }
if (-not $Version) { $Version = 'unknown' }

# The checked-in feed must match its catalog source before taking a snapshot.
& python -B (Join-Path $repoRoot 'scripts/messages/generate_feed.py') --check
if ($LASTEXITCODE -ne 0) { throw 'assets/messages/feed.json failed regeneration check.' }
if (-not (Get-Command node -ErrorAction SilentlyContinue)) {
    throw 'Node.js is required to validate assets/messages/feed.json before packaging.'
}
& node $feedValidator
if ($LASTEXITCODE -ne 0) { throw 'assets/messages/feed.json failed validation.' }
$pinsVersion = Get-PinsVersion (Join-Path $installerDir 'config\pins.toml')
if ($Version -ne $pinsVersion) {
    throw "payload version $Version does not match the feed's pinned version $pinsVersion."
}

if (-not $CrtDir) { $CrtDir = Get-DefaultCrtDir }
if (-not $CrtDir -or -not (Test-Path -LiteralPath $CrtDir)) {
    throw "app-local C++ runtime directory not found. Install the Visual C++ runtime files (Visual Studio Build Tools, 'VC++ 2022 redistributable') or pass -CrtDir."
}

# name -> directory it comes from. The runtime DLLs are the ones the binaries
# import (checked below); the rest of Machine.VC143.CRT is for other languages
# and for WinRT/ConcRT, which nothing here uses.
$payloadBackends = @(Get-PayloadBackends -BuildDir $SourceDir)
$preparation = Get-PreparationPayload -Directory $SourceDir
$wanted = [ordered]@{
    'rb_blitz.exe'             = $SourceDir
    'rb_blitz_load_monitor.exe' = $SourceDir
    'graphics-preparation.json' = $SourceDir
    'collect_diagnostics.ps1' = $SourceDir
    'Collect Diagnostics.cmd' = $SourceDir
    'msvcp140.dll'             = $CrtDir
    'msvcp140_atomic_wait.dll' = $CrtDir
    'vcruntime140.dll'         = $CrtDir
    'vcruntime140_1.dll'       = $CrtDir
    'assets/messages/feed.json' = $repoRoot
}

foreach ($runtimeFile in (Get-PayloadRuntimeFiles -BuildDir $SourceDir)) {
    $wanted[$runtimeFile] = $SourceDir
}

foreach ($license in (Get-PayloadLicenseFiles -BuildDir $SourceDir -RepoRoot $repoRoot)) {
    $wanted[$license.Name] = $license.Source
}

function Get-WantedSource {
    param($Entry)
    if (Test-Path -LiteralPath $Entry.Value -PathType Leaf) { return $Entry.Value }
    return Join-Path $Entry.Value $Entry.Key
}

# Local message images are copied beside the feed, even though the current
# inbox row material binding cannot display them yet. Keep the payload input
# constrained to the feed's local-name and size contract; never copy a link.
$messagesAssets = Join-Path $repoRoot 'assets/messages'
$seenMessageIcons = New-Object System.Collections.Generic.HashSet[string] ([System.StringComparer]::OrdinalIgnoreCase)
foreach ($iconFile in (Get-ChildItem -LiteralPath $messagesAssets -File)) {
    if ($iconFile.Extension -notin @('.png', '.jpg', '.jpeg')) { continue }
    if ($iconFile.Name -notmatch '^[a-z0-9][a-z0-9_-]{0,63}\.(png|jpg|jpeg)$') {
        throw "invalid local message icon name: $($iconFile.Name)"
    }
    if (($iconFile.Attributes -band [IO.FileAttributes]::ReparsePoint) -or
        $iconFile.Length -gt 1MB -or -not $seenMessageIcons.Add($iconFile.Name)) {
        throw "unsafe, oversized or ambiguous local message icon: $($iconFile.Name)"
    }
    $wanted[('assets/messages/' + $iconFile.Name)] = $repoRoot
}

# Where the loader that was actually shipped came from, kept in a variable of its own: naming
# it $VulkanLoaderDir would be the same variable as the -VulkanLoaderDir parameter (PowerShell
# names are case-insensitive), and assigning it here would wipe the answer before it is read -
# which is what made every -VulkanLoaderDir silently fall through to the search below until
# 2026-10-14 (measured: a -VulkanLoaderDir holding a 22-byte vulkan-1.dll still shipped
# System32's 1,452,408-byte copy).
$vulkanLoaderSource = ''
$vulkanLoaderOrigin = ''
if ($payloadBackends -contains 'vulkan') {
    $vulkanLoaderSource = Get-VulkanLoaderDir -Explicit $VulkanLoaderDir
    if (-not $VulkanLoaderDir -and (Test-Path -LiteralPath (Join-Path $SourceDir 'vulkan-1.dll'))) {
        $vulkanLoaderSource = $SourceDir
    }
    if ($vulkanLoaderSource) {
        $vulkanLoaderOrigin = if ($VulkanLoaderDir) { 'override' } elseif ($vulkanLoaderSource -eq $SourceDir) { 'staged' } else { 'external' }
        $wanted['vulkan-1.dll'] = $vulkanLoaderSource
    } elseif (-not $AllowMissingVulkanLoader) {
        throw ("the build offers Vulkan ($SourceDir was configured with REXGLUE_USE_VULKAN=ON), but no " +
               "vulkan-1.dll was found to ship: none at `$env:VULKAN_SDK\Bin, under C:\VulkanSDK\*\Bin, or in " +
               "`$env:WINDIR\System32. Install the Vulkan runtime (GPU driver or the LunarG SDK), pass " +
               '-VulkanLoaderDir, or pass -AllowMissingVulkanLoader to ship a payload that offers ' +
               'Vulkan only where the machine already has a loader.')
    } else {
        Write-Warning 'no vulkan-1.dll found; this payload offers Vulkan only where the machine has a loader'
    }
}

$missing = @()
foreach ($entry in $wanted.GetEnumerator()) {
    $path = Get-WantedSource $entry
    if (-not (Test-Path -LiteralPath $path)) { $missing += $path }
}
if ($missing.Count -gt 0) {
    throw ("missing input files:`n  " + ($missing -join "`n  "))
}

if ($Clean -and (Test-Path -LiteralPath $PayloadDir)) {
    # .NET's own recursive delete, not Remove-Item -Recurse: Windows PowerShell 5.1's
    # recursion can fail with a spurious "Could not find file" for a file it did manage
    # to delete - measured 2026-10-15, on this directory, on msvcp140_atomic_wait.dll,
    # which aborted the rebuild after deleting only part of the old snapshot.
    [System.IO.Directory]::Delete((Resolve-Path -LiteralPath $PayloadDir).Path, $true)
}
New-Item -ItemType Directory -Force -Path $PayloadDir | Out-Null

$entries = @()
foreach ($entry in $wanted.GetEnumerator()) {
    $source = Get-WantedSource $entry
    $destination = Join-Path $PayloadDir $entry.Key
    $destinationParent = Split-Path -Parent $destination
    New-Item -ItemType Directory -Force -Path $destinationParent | Out-Null
    Copy-Item -LiteralPath $source -Destination $destination -Force
    $item = Get-Item -LiteralPath $destination
    $hash = (Get-FileHash -LiteralPath $destination -Algorithm SHA256).Hash.ToLowerInvariant()
    $entries += [pscustomobject]@{
        Name   = $entry.Key
        Size   = $item.Length
        Sha256 = $hash
        Full   = $destination
    }
}

# Every DLL the payload imports has to be either part of the payload or part of
# Windows; anything else is the redistributable being absent from the snapshot.
if (-not $SkipDependencyCheck) {
    $reader = $null
    foreach ($candidate in @('llvm-readobj.exe', 'llvm-readobj')) {
        $command = Get-Command $candidate -ErrorAction SilentlyContinue
        if ($command) { $reader = $command.Source; break }
    }
    if (-not $reader -and (Test-Path -LiteralPath 'C:\Program Files\LLVM\bin\llvm-readobj.exe')) {
        $reader = 'C:\Program Files\LLVM\bin\llvm-readobj.exe'
    }
    if (-not $reader) {
        Write-Warning 'llvm-readobj was not found, so the payload''s DLL imports were not checked.'
    }
    else {
        $present = New-Object System.Collections.Generic.HashSet[string]
        foreach ($item in $entries) { [void] $present.Add($item.Name.ToLowerInvariant()) }
        $systemDir = Join-Path $env:WINDIR 'System32'
        $problems = @()
        foreach ($item in $entries) {
            if ([IO.Path]::GetExtension($item.Name) -notin @('.exe', '.dll')) { continue }
            foreach ($import in (Get-PeImports -Path $item.Full -Reader $reader)) {
                if ($import.StartsWith('api-ms-win-') -or $import.StartsWith('ext-ms-')) { continue }
                if ($present.Contains($import)) { continue }
                if (Test-Path -LiteralPath (Join-Path $systemDir $import)) { continue }
                $problems += "$($item.Name) imports $import, which is neither in the payload nor a Windows DLL"
            }
        }
        if ($problems.Count -gt 0) {
            throw ("the payload would not run:`n  " + ($problems -join "`n  "))
        }
    }
}

$manifest = New-Object System.Collections.Generic.List[string]
$manifest.Add('# Generated by tools/make_payload.ps1 - do not edit.')
$manifest.Add('# Snapshot of the recompiled build the installer places; read back by')
$manifest.Add('# rb_blitz_setup_helper.exe (verify-payload). Same format as')
$manifest.Add('# config/game_fingerprints.toml, which is what the runtime checks.')
$manifest.Add('schema_version = 1')
$manifest.Add('')
$manifest.Add('[game]')
$manifest.Add("name = `"rb_blitz $Version (win-$Architecture)`"")
# The snapshot's provenance: what this copy is a copy *of*. build.ps1 refuses to reuse a
# snapshot whose provenance does not match the tree it is about to embed, so a stale payload
# cannot be shipped silently (see tools/payload_provenance.ps1). The keys are read back by
# build.ps1 and ignored by the helper, which verifies the [[files]] entries alone.
$manifest.Add('')
$manifest.Add('[payload]')
$manifest.Add("backends = `"$($payloadBackends -join ',')`"")
$manifest.Add("commit = `"$Commit`"")
$manifest.Add("vulkan_loader_origin = `"$vulkanLoaderOrigin`"")
$manifest.Add('')
$manifest.Add('[graphics_preparation]')
$manifest.Add('schema = 1')
$manifest.Add("catalogue_sha256 = `"$($preparation.Sha256)`"")
$manifest.Add("sources = $($preparation.Sources)")
foreach ($path in $preparation.Counts.Keys) {
    $manifest.Add("$($path.Replace('/', '_')) = $($preparation.Counts[$path])")
}
$manifest.Add('coverage = "observed recipes; dynamic combinations and other hardware remain unproven"')
foreach ($item in $entries) {
    $manifest.Add('')
    $manifest.Add('[[files]]')
    $manifest.Add("role = `"payload-$($item.Name)`"")
    $manifest.Add("path = `"$($item.Name)`"")
    $manifest.Add("size = $($item.Size)")
    $manifest.Add("sha256 = `"$($item.Sha256)`"")
}
$manifestPath = Join-Path $PayloadDir 'payload-manifest.toml'
# LF and a trailing newline: the manifest is compared and re-read, not diffed by
# eye, but a stable byte-for-byte result keeps it reproducible.
[System.IO.File]::WriteAllText($manifestPath, (($manifest -join "`n") + "`n"), (New-Object System.Text.UTF8Encoding $false))

$total = ($entries | Measure-Object -Property Size -Sum).Sum
Write-Host ("payload snapshot: {0} files, {1:N1} MiB -> {2}" -f $entries.Count, ($total / 1MB), $PayloadDir)
foreach ($item in $entries) {
    Write-Host ("  {0,-26} {1,12:N0} bytes  {2}" -f $item.Name, $item.Size, $item.Sha256.Substring(0, 16))
}

# Which graphics backends the shipped plugin contains, from the build tree that produced it: the
# same pair of switches controller-settings/CMakeLists.txt and CMakeLists.txt read. The loader was handled
# above (it is fatal to be missing when the build offers Vulkan, unless the caller opted out).
if ($payloadBackends.Count -gt 0) {
    Write-Host ("payload renderer backends: {0} (recorded in the manifest)" -f ($payloadBackends -join ', '))
    if ($payloadBackends -notcontains 'vulkan') {
        Write-Warning 'this payload cannot offer Vulkan; configure with -DREXGLUE_USE_VULKAN=ON (the Windows presets do)'
    }
} else {
    Write-Warning "no CMakeCache.txt in $SourceDir, so the payload's renderer backends were not read"
}

if ($Zip) {
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    New-Item -ItemType Directory -Force -Path (Split-Path -Parent $ZipPath) | Out-Null
    if (Test-Path -LiteralPath $ZipPath) { Remove-Item -LiteralPath $ZipPath -Force }
    # CreateFromDirectory puts the contents at the archive root, which is where
    # the helper looks for payload-manifest.toml. Zip entries carry the source
    # mtimes, so the archive is not byte-reproducible: pin the sha256 printed by
    # the run that produced the published asset.
    [System.IO.Compression.ZipFile]::CreateFromDirectory($PayloadDir, $ZipPath, [System.IO.Compression.CompressionLevel]::Optimal, $false)
    # Not $zip: variable names are case-insensitive, so that would be the [switch] $Zip parameter.
    $archive = Get-Item -LiteralPath $ZipPath
    $zipHash = (Get-FileHash -LiteralPath $ZipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    Write-Host ''
    Write-Host "release asset: $ZipPath"
    Write-Host ("  size   = {0}" -f $archive.Length)
    Write-Host ("  sha256 = {0}" -f $zipHash)
    Write-Host '  Use these with build.ps1 -PayloadUrl/-PayloadSha256, or [payload] in config/pins.toml.'
}

Write-Host "manifest: $manifestPath"
