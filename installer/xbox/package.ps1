#Requires -Version 7.4
[CmdletBinding()]
param(
    [ValidatePattern('^10\.0\.\d+\.\d+$')]
    [string]$SdkVersion = '10.0.26100.0',
    [string]$VCLibs,
    [ValidatePattern('^[0-9A-Fa-f]{40}$')]
    [string]$SigningThumbprint,
    [ValidateSet('Probe', 'Bundled', 'Importer')]
    [string]$Mode = 'Probe',
    [string]$GameDir,
    [string]$DevelopmentConsole,
    [hashtable]$Result
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$notifyBuild = -not (Get-Variable -Name rbBlitzBuildInProgress -ValueOnly -ErrorAction Ignore)
$notify = Join-Path $PSScriptRoot '../../scripts/send-ntfy.ps1'
trap {
    if ($notifyBuild) {
        & $notify -Title 'Xbox package build failed' `
            -Message 'Rock Band Blitz Xbox package build failed. See the build output for details.'
    }
    break
}
$checkout = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$output = Join-Path $checkout 'out/xbox-dev-mode'
$sdkBin = Join-Path ${env:ProgramFiles(x86)} "Windows Kits/10/bin/$SdkVersion/x64"
$makeappx = (Get-Item -LiteralPath (Join-Path $sdkBin 'makeappx.exe')).FullName
$signtool = (Get-Item -LiteralPath (Join-Path $sdkBin 'signtool.exe')).FullName
$icon = (Get-Item -LiteralPath (Join-Path $checkout 'assets/icon/blitz-uwp.png')).FullName

function Get-PackageSource([string]$Root, [string]$RelativePath) {
    $path = Join-Path $Root $RelativePath
    $file = Get-Item -LiteralPath $path -ErrorAction SilentlyContinue
    if ($file -isnot [IO.FileInfo] -or $file.Length -eq 0 -or
        ($file.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        throw "A regular, nonempty package input is required at '$path'."
    }
    return $file.FullName
}

function Copy-PackageSource([string]$Root, [string]$RelativePath, [string]$Destination) {
    $source = Get-PackageSource $Root $RelativePath
    New-Item -ItemType Directory -Path (Split-Path -Parent $Destination) -Force | Out-Null
    Copy-Item -LiteralPath $source -Destination $Destination
}

function Save-PackageImage([System.Drawing.Image]$Source, [string]$Destination,
                           [int]$Width, [int]$Height) {
    $bitmap = [System.Drawing.Bitmap]::new($Width, $Height)
    try {
        $graphics = [System.Drawing.Graphics]::FromImage($bitmap)
        try {
            $graphics.InterpolationMode = 'HighQualityBicubic'
            $scale = [Math]::Min($Width / $Source.Width, $Height / $Source.Height)
            $drawWidth = [int]($Source.Width * $scale)
            $drawHeight = [int]($Source.Height * $scale)
            $graphics.DrawImage($Source, [System.Drawing.Rectangle]::new(
                [int](($Width - $drawWidth) / 2), [int](($Height - $drawHeight) / 2),
                $drawWidth, $drawHeight))
        } finally {
            $graphics.Dispose()
        }
        $bitmap.Save($Destination, [System.Drawing.Imaging.ImageFormat]::Png)
    } finally {
        $bitmap.Dispose()
    }
}

function Assert-ImporterPackage([string]$Path) {
    $archive = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        foreach ($entry in $archive.Entries) {
            $name = $entry.FullName.Replace('\', '/')
            if ($name -match '^(Game|Import)/' -or
                $name -match '\.(xex|hdr|ark|stfs|con|live|pirs|zip)$') {
                throw "Importer package contains game input '$name'."
            }
        }
    } finally {
        $archive.Dispose()
    }
}

if ($GameDir -and $Mode -ne 'Bundled') { throw 'Specify -Mode Bundled to supply -GameDir.' }
$isGame = $Mode -ne 'Probe'
if ($isGame) {
    $runtime = Join-Path $checkout 'out/build/xbox-uwp-amd64-release'
    $hostBuild = Join-Path $checkout 'out/build/win-amd64-release'
    $runtimeFiles = @(
        'rb_blitz.exe',
        'rexapp.dll', 'rexapu.dll', 'rexapu-xaudio2.dll', 'rexbase.dll', 'rexfilesystem.dll',
        'rexgpu.dll', 'rexgpu-xenos-d3d12.dll', 'rexgpu-xenos-null.dll',
        'rexhid.dll', 'rexhid-uwp.dll', 'rexkernel.dll', 'rexppc.dll',
        'rexui.dll', 'rexui-uwp.dll', 'rexxam.dll', 'rexxbdm.dll'
    )
    $binaries = foreach ($name in $runtimeFiles) { Get-PackageSource $runtime $name }
    $controllerValidator = Get-PackageSource $hostBuild 'rb_blitz_controller_schemes.exe'
    $readobj = (Get-Command llvm-readobj.exe -CommandType Application).Source
    $manifest = Join-Path $PSScriptRoot "AppxManifest.$Mode.xml"
} else {
    $probeBuild = Join-Path $output 'build'
    $binaries = @(
        (Get-PackageSource $probeBuild 'rb_blitz_xbox_probe.exe'),
        (Get-PackageSource $probeBuild 'rb_blitz_xbox_probe_module.dll')
    )
    $manifest = Join-Path $PSScriptRoot 'AppxManifest.xml'
}
[xml]$appx = Get-Content -LiteralPath $manifest -Raw
$packageIdentity = $appx.Package.Identity.Name
$packageName = "$packageIdentity.x64.appx"
$certificateName = "$packageIdentity.cer"
$dependenciesPath = Join-Path $output 'dependencies'
$frameworkName = 'Microsoft.VCLibs.x64.14.00.appx'
if ($DevelopmentConsole) {
    . (Join-Path $PSScriptRoot 'device-portal.ps1')
    $identity = $appx.Package.Identity
    $identity.Version = (Get-XboxDevelopmentVersion $DevelopmentConsole $identity (Join-Path $output $packageName)).ToString()
}
if (-not $VCLibs) {
    $defaultFramework = Join-Path ${env:ProgramFiles(x86)} (
        "Microsoft SDKs/Windows Kits/10/ExtensionSDKs/Microsoft.VCLibs/14.0/AppX/Retail/x64/$frameworkName")
    if (Test-Path -LiteralPath $defaultFramework) { $VCLibs = $defaultFramework }
}
if ($VCLibs) { $VCLibs = (Get-Item -LiteralPath $VCLibs).FullName }

$output = (New-Item -ItemType Directory -Path $output -Force).FullName
$work = [IO.Path]::GetFullPath((Join-Path $output "pack-$([guid]::NewGuid())"))
if ([IO.Path]::GetDirectoryName($work) -ne $output) { throw 'Invalid package staging directory.' }
try {
    $layout = Join-Path $work 'layout'
    $assetDirectory = New-Item -ItemType Directory -Path (Join-Path $layout 'Assets') -Force
    $layoutManifest = Join-Path $layout 'AppxManifest.xml'
    if ($DevelopmentConsole) { $appx.Save($layoutManifest) }
    else { Copy-Item -LiteralPath $manifest -Destination $layoutManifest }
    Copy-Item -LiteralPath $binaries -Destination $layout

    if ($isGame) {
        # Audit the staged images so the package contains the exact files checked here.
        foreach ($name in $runtimeFiles) {
            $image = Join-Path $layout $name
            $details = @(& $readobj --file-headers --coff-imports $image)
            if (-not ($details -match 'Machine: IMAGE_FILE_MACHINE_AMD64')) {
                throw "Expected an x64 PE binary for $name."
            }
            if ($name -eq 'rb_blitz.exe' -and
                -not ($details -match 'IMAGE_DLL_CHARACTERISTICS_APPCONTAINER')) {
                throw 'rb_blitz.exe is missing the AppContainer flag. Build the Xbox UWP preset.'
            }
            if ($details -match '^\s+Name: (SDL3|TracyClient|vulkan-1)\.dll\s*$') {
                throw "A desktop-only import was found in $name."
            }
            $desktopCrt = ($details -match '^\s+Name: (msvcp140|vcruntime140|concrt140|vccorlib140|vcomp140)(_[a-z0-9_]+)?\.dll\s*$') `
                -notmatch '_app\.dll\s*$'
            if ($desktopCrt) {
                throw "$name imports desktop Visual C++ runtime DLLs. Rebuild with the x64 Store libraries."
            }
        }

        if ($Mode -eq 'Bundled') {
            $fingerprint = Get-PackageSource $hostBuild 'rb_blitz_fingerprint.exe'
            $gameRoot = if ($GameDir) { $GameDir } else { Join-Path $checkout 'game' }
            $stagedGame = Join-Path $layout 'Game'
            $gameFiles = @('default.xex', 'gen/main_xbox.hdr', 'gen/main_xbox_0.ark')
            foreach ($name in $gameFiles) {
                Copy-PackageSource $gameRoot $name (Join-Path $stagedGame $name)
            }
            & $fingerprint --project-dir $checkout --root $stagedGame --all

            $ultimateRoot = Join-Path $gameRoot 'ultimate'
            $stagedUltimate = Join-Path $stagedGame 'ultimate'
            $ultimateFingerprints = Join-Path $checkout 'installer/config/ultimate_fingerprints.toml'
            foreach ($entry in @(
                @{ Path = 'gen/patch_xbox.hdr'; Role = 'ultimate-archive-header' },
                @{ Path = 'gen/patch_xbox_0.ark'; Role = 'ultimate-archive-data' }
            )) {
                Copy-PackageSource $ultimateRoot $entry.Path (Join-Path $stagedUltimate $entry.Path)
                & $fingerprint --project-dir $checkout --fingerprints $ultimateFingerprints `
                    --root $stagedUltimate --role $entry.Role
            }
        }

        Copy-PackageSource $checkout 'assets/messages/feed.json' (Join-Path $assetDirectory 'messages/feed.json')
        Copy-PackageSource $checkout 'LICENSE' (Join-Path $assetDirectory 'Licenses/Project/LICENSE')
        Copy-PackageSource $checkout 'assets/controller/Attributions.txt' (
            Join-Path $assetDirectory 'controller/Attributions.txt')
        $runtimeNotices = Get-Content -LiteralPath (Join-Path $checkout 'installer/config/runtime-licenses.json') -Raw |
            ConvertFrom-Json
        foreach ($notice in $runtimeNotices) {
            if ('windows' -in $notice.platforms -and $notice.from -and -not $notice.when -and
                $notice.from -notlike 'rexglue-sdk/thirdparty/sdl3/*') {
                Copy-PackageSource $checkout $notice.from (Join-Path $assetDirectory "Licenses/Runtime/$($notice.to)")
            }
        }

        $controllerPacker = Join-Path $checkout 'scripts/controllers/controller_schemes.ps1'
        $controllerDestination = Join-Path $assetDirectory 'controller/schemes'
        $projectSchemes = @(
            'keyboard-mouse', 'meta-quest-2', 'meta-quest-3', 'nintendo-switch-2-joycon',
            'nintendo-switch-2-pro-controller', 'nintendo-switch-joycon',
            'nintendo-switch-pro-controller', 'playstation-3', 'playstation-4', 'playstation-5',
            'steam-deck', 'xbox-series'
        )
        foreach ($scheme in $projectSchemes) {
            $schemeRoot = Join-Path $checkout "assets/controller/$scheme"
            & $controllerPacker -Validate -Pack -Scheme $schemeRoot -ToolPath $controllerValidator -Destination $controllerDestination
        }
    }

    Add-Type -AssemblyName System.Drawing.Common
    $source = [System.Drawing.Image]::FromFile($icon)
    try {
        foreach ($logo in @{
            'StoreLogo.png' = 50
            'Square44x44Logo.png' = 44
            'Square150x150Logo.png' = 150
        }.GetEnumerator()) {
            $size = $logo.Value
            Save-PackageImage $source (Join-Path $assetDirectory $logo.Key) $size $size
        }
    } finally {
        $source.Dispose()
    }

    if ($isGame) {
        $logo = [System.Drawing.Image]::FromFile((Get-PackageSource $checkout 'assets/logo/logo.png'))
        try {
            Save-PackageImage $logo (Join-Path $assetDirectory 'SplashScreen.png') 620 300
            Save-PackageImage $logo (Join-Path $assetDirectory 'SplashScreen.scale-200.png') 1240 600
        } finally {
            $logo.Dispose()
        }
    }

    $package = Join-Path $work $packageName
    & $makeappx pack /d $layout /p $package /h SHA256
    if ($Mode -eq 'Importer') { Assert-ImporterPackage $package }

    $publisher = $appx.Package.Identity.Publisher
    if ($SigningThumbprint) {
        $certificate = Get-Item -LiteralPath "Cert:/CurrentUser/My/$SigningThumbprint"
        if ($certificate.Subject -cne $publisher -or -not $certificate.HasPrivateKey) {
            throw "The signing certificate must have a private key and subject '$publisher'."
        }
        $signingArgs = @('/sha1', $SigningThumbprint)
    } else {
        $rsa = [System.Security.Cryptography.RSA]::Create(2048)
        try {
            $request = [System.Security.Cryptography.X509Certificates.CertificateRequest]::new(
                $publisher, $rsa, [System.Security.Cryptography.HashAlgorithmName]::SHA256,
                [System.Security.Cryptography.RSASignaturePadding]::Pkcs1)
            $request.CertificateExtensions.Add(
                [System.Security.Cryptography.X509Certificates.X509BasicConstraintsExtension]::new($false, $false, 0, $true))
            $request.CertificateExtensions.Add(
                [System.Security.Cryptography.X509Certificates.X509KeyUsageExtension]::new('DigitalSignature', $true))
            $usage = [System.Security.Cryptography.OidCollection]::new()
            [void]$usage.Add([System.Security.Cryptography.Oid]::new('1.3.6.1.5.5.7.3.3'))
            $request.CertificateExtensions.Add(
                [System.Security.Cryptography.X509Certificates.X509EnhancedKeyUsageExtension]::new($usage, $false))
            $certificate = $request.CreateSelfSigned([DateTimeOffset]::UtcNow.AddMinutes(-5),
                                                     [DateTimeOffset]::UtcNow.AddYears(1))
            $pfx = Join-Path $work 'signing.pfx'
            $password = [Guid]::NewGuid().ToString('N')
            [IO.File]::WriteAllBytes($pfx, $certificate.Export('Pfx', $password))
        } finally {
            $rsa.Dispose()
        }
        $signingArgs = @('/f', (Get-Item -LiteralPath $pfx).FullName, '/p', $password)
    }

    try {
        & $signtool sign /debug /fd SHA256 @signingArgs $package
        [IO.File]::WriteAllBytes((Join-Path $work $certificateName), $certificate.Export('Cert'))
    } finally {
        $certificate.Dispose()
    }

    if ($VCLibs) {
        $frameworkLayout = Join-Path $work 'vclibs'
        & $makeappx unpack /p $VCLibs /d $frameworkLayout
        [xml]$framework = Get-Content -LiteralPath (Join-Path $frameworkLayout 'AppxManifest.xml') -Raw
        $identity = $framework.Package.Identity
        $required = $appx.Package.Dependencies.PackageDependency
        if ($identity.Name -ne $required.Name -or $identity.Publisher -ne $required.Publisher -or
            $identity.ProcessorArchitecture -ne 'x64' -or [version]$identity.Version -lt [version]$required.MinVersion -or
            $framework.Package.Properties.Framework -ne 'true') {
            throw "Supply the x64 UWP VCLibs framework ($($required.Name), $($required.MinVersion) or newer)."
        }
        & $signtool verify /pa $VCLibs
        New-Item -ItemType Directory -Path $dependenciesPath -Force | Out-Null
        Copy-Item -LiteralPath $VCLibs -Destination (Join-Path $dependenciesPath $frameworkName) -Force
    } elseif (-not (Test-Path -LiteralPath (Join-Path $dependenciesPath $frameworkName))) {
        Write-Warning 'Provide -VCLibs for a console missing the required x64 UWP framework.'
    }

    Move-Item -LiteralPath $package,(Join-Path $work $certificateName) -Destination $output -Force
    Get-FileHash -LiteralPath (Join-Path $output $packageName)
    if ($Mode -eq 'Bundled') {
        Write-Host 'Private Xbox Dev Mode package contains the verified retail game and Ultimate archives.'
    } elseif ($Mode -eq 'Importer') {
        Write-Host 'Xbox Dev Mode importer package is ready for user-supplied game files.'
    }
} finally {
    if (Test-Path -LiteralPath $work) { Remove-Item -LiteralPath $work -Recurse -Force }
}
$packagePath = Join-Path $output $packageName
$packageVersion = $appx.Package.Identity.Version
if ($null -ne $Result) {
    $Result.Path = $packagePath
    $Result.Version = $packageVersion
}
if ($notifyBuild) {
    & $notify -Title 'Xbox package build completed' `
        -Message "Built Rock Band Blitz Xbox package $packageVersion. Package: $packagePath"
}
