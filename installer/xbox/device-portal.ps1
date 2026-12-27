function Invoke-DevicePortal {
    param([int]$Timeout = 15, [string[]]$Arguments)

    $PSNativeCommandUseErrorActionPreference = $false
    $response = & curl.exe --insecure --silent --show-error --fail-with-body --connect-timeout 5 --max-time $Timeout @Arguments
    if ($LASTEXITCODE -ne 0) { throw "Device Portal request failed (curl exit ${LASTEXITCODE}). $response" }
    $response
}

function Get-XboxPackageManifest([string]$Path) {
    $archive = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $reader = [IO.StreamReader]::new($archive.GetEntry('AppxManifest.xml').Open())
        try { [xml]$reader.ReadToEnd() } finally { $reader.Dispose() }
    } finally { $archive.Dispose() }
}

function Get-XboxInstalledPackages([string]$ConsoleIp, $Identity) {
    $packages = Invoke-DevicePortal -Arguments @("https://${ConsoleIp}:11443/api/app/packagemanager/packages") | ConvertFrom-Json
    $packages.InstalledPackages | Where-Object {
        $_.PackageFullName -like "$($Identity.Name)_*_x64__*" -and $_.Publisher -eq $Identity.Publisher
    }
}

function Get-XboxDevelopmentVersion([string]$ConsoleIp, $Identity, [string]$PreviousPackage) {
    $version = [version]$Identity.Version
    $previousVersions = @()
    if (Test-Path -LiteralPath $PreviousPackage -PathType Leaf) {
        $previousVersions += [version](Get-XboxPackageManifest $PreviousPackage).Package.Identity.Version
    }
    try {
        $previousVersions += Get-XboxInstalledPackages $ConsoleIp $Identity | ForEach-Object {
            [version]($_.PackageFullName.Split('_')[1])
        }
    } catch {
        Write-Warning "Could not read installed Xbox versions. $($_.Exception.Message)"
    }
    $latest = $previousVersions | Sort-Object -Descending | Select-Object -First 1
    if ($latest -and $latest -ge $version) {
        if ($latest.Build -eq 65535) { throw "Advance the AppX major or minor version beyond $latest in the source manifest." }
        $version = [version]::new($latest.Major, $latest.Minor, ($latest.Build + 1), 0)
    }
    $version
}
