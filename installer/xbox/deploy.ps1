#Requires -Version 7.4
[CmdletBinding(SupportsShouldProcess)]
param(
    [Parameter(Mandatory)]
    [System.Net.IPAddress]$Address,
    [ValidatePattern('^[A-Za-z0-9]+$')]
    [string]$Pin,
    [ValidatePattern('^10\.0\.\d+\.\d+$')]
    [string]$SdkVersion = '10.0.26100.0',
    [ValidateSet('Probe', 'Bundled', 'Importer')]
    [string]$Mode = 'Probe'
)

$ErrorActionPreference = 'Stop'
$PSNativeCommandUseErrorActionPreference = $true
$output = Join-Path $PSScriptRoot '../../out/xbox-dev-mode'
$package = Get-Item -LiteralPath (Join-Path $output "RBBlitz.DevMode$Mode.x64.appx")
$framework = Join-Path $output 'dependencies/Microsoft.VCLibs.x64.14.00.appx'
$tool = Get-Item -LiteralPath (Join-Path ${env:ProgramFiles(x86)} (
    "Windows Kits/10/bin/$SdkVersion/x64/WinAppDeployCmd.exe"))

$arguments = @('install', '-file', $package.FullName, '-ip', $Address.ToString())
if (Test-Path -LiteralPath $framework -PathType Leaf) {
    $arguments += '-dependency', (Get-Item -LiteralPath $framework).FullName
}
if ($Pin) { $arguments += '-pin', $Pin }

if ($PSCmdlet.ShouldProcess($Address.ToString(), "Install $($package.Name)")) {
    & $tool.FullName @arguments
}
