#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidateSet('Importer', 'Bundled')]
    [string]$Mode = 'Importer',
    [string]$ConsoleIp = 'xbox',
    [string]$VCLibs
)

$ErrorActionPreference = 'Stop'
$notify = Join-Path $PSScriptRoot '../../scripts/send-ntfy.ps1'
trap {
    & $notify -Title 'Xbox deployment failed' `
        -Message 'Rock Band Blitz Xbox deployment failed. See the deployment output for details.'
    break
}
. (Join-Path $PSScriptRoot 'device-portal.ps1')
$output = Join-Path $PSScriptRoot '../../out/xbox-dev-mode'
$packageName = "RBBlitz.DevMode$Mode.x64.appx"
$packagePath = Join-Path $output $packageName
if (-not (Test-Path -LiteralPath $packagePath -PathType Leaf)) {
    throw "Signed Xbox package missing at $packagePath. Run build-xbox to create it."
}
$package = Get-Item -LiteralPath $packagePath
$api = "https://${ConsoleIp}:11443/api"

try {
    $identity = (Get-XboxPackageManifest $package.FullName).Package.Identity
    if ($identity.Name -ne "RBBlitz.DevMode$Mode" -or $identity.ProcessorArchitecture -ne 'x64') {
        throw "Package manifest does not match $packageName."
    }
    if (-not $VCLibs) {
        $stagedFramework = Join-Path $output 'dependencies/Microsoft.VCLibs.x64.14.00.appx'
        if (Test-Path -LiteralPath $stagedFramework -PathType Leaf) { $VCLibs = $stagedFramework }
    }

    $headers = Invoke-DevicePortal -Arguments @('--dump-header', '-', '--output', 'NUL', "$api/os/info")
    $cookie = $headers | Select-String '^Set-Cookie: CSRF-Token=([^;]+)' | Select-Object -First 1
    if (-not $cookie) { throw 'Device Portal did not return a CSRF token.' }
    $token = $cookie.Matches[0].Groups[1].Value
    $upload = @('--header', "X-CSRF-Token: $token", '--cookie', "CSRF-Token=$token",
        '--form', ('file=@"{0}";type=application/octet-stream' -f $package.FullName))
    if ($VCLibs) {
        $framework = Get-Item -LiteralPath $VCLibs
        $upload += '--form', ('file=@"{0}";type=application/octet-stream' -f $framework.FullName)
    }
    $upload += "$api/app/packagemanager/package?package=$([uri]::EscapeDataString($package.Name))"
    Write-Host "Installing $($identity.Name) $($identity.Version) on $ConsoleIp"
    Invoke-DevicePortal -Timeout 600 -Arguments $upload | Out-Host

    $deployment = $null
    for ($attempt = 0; $attempt -lt 90; ++$attempt) {
        $state = Invoke-DevicePortal -Arguments @("$api/app/packagemanager/state")
        $deployment = $state | ConvertFrom-Json
        if ($deployment.Success -is [bool]) { break }
        Start-Sleep -Seconds 2
    }
    if ($deployment.Success -ne $true) {
        throw "Device Portal did not confirm installation. Last state: $state"
    }
    $installed = Get-XboxInstalledPackages $ConsoleIp $identity | Where-Object {
        $_.PackageFullName -like "$($identity.Name)_$($identity.Version)_x64__*"
    } | Select-Object -First 1
    if (-not $installed) { throw "Device Portal did not list $($identity.Name) version $($identity.Version)." }
    Write-Host "Verified installed Xbox package $($installed.PackageFullName)"
} catch {
    throw "Xbox deployment failed. Signed AppX available at $($package.FullName). $($_.Exception.Message)"
}
& $notify -Title 'Xbox deployment verified' `
    -Message "Verified Rock Band Blitz version $($identity.Version) on Xbox."
