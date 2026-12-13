# Opt-in Windows portable ZIP acceptance using an English desktop and a real STFS source.
[CmdletBinding()]
param(
    [Parameter(Mandatory = $true)][string]$Zip,
    [Parameter(Mandatory = $true)][string]$GamePackage,
    [int]$TimeoutSeconds = 120
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$source = (Resolve-Path -LiteralPath $GamePackage).Path
$archive = (Resolve-Path -LiteralPath $Zip).Path
$workspace = (Resolve-Path -LiteralPath (Join-Path $PSScriptRoot '../..')).Path
$receipt = Join-Path $workspace ('out/portable-acceptance/' + [guid]::NewGuid().ToString('N'))
$extracted = Join-Path $receipt 'Extracted copy'
$relocated = Join-Path $receipt 'Moved copy'
$capture = Join-Path $PSScriptRoot '../diagnostics/capture_window.ps1'
New-Item -ItemType Directory -Path $receipt -Force | Out-Null
Expand-Archive -LiteralPath $archive -DestinationPath $extracted
$desktop = [Windows.Automation.AutomationElement]::RootElement

function Wait-For($process, [scriptblock]$check) {
    $deadline = (Get-Date).AddSeconds($TimeoutSeconds)
    do {
        if ($process.HasExited) { throw "Portable process exited early ($($process.ExitCode))." }
        $found = & $check
        if ($found) { return $found }
        Start-Sleep -Milliseconds 200
    } while ((Get-Date) -lt $deadline)
    throw 'Timed out waiting for the portable setup or game.'
}

function Find-Control($process, $type, [string]$name) {
    $owner = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::ProcessIdProperty, $process.Id)
    $controlType = [Windows.Automation.PropertyCondition]::new(
        [Windows.Automation.AutomationElement]::ControlTypeProperty, $type)
    foreach ($window in $desktop.FindAll([Windows.Automation.TreeScope]::Children, $owner)) {
        foreach ($control in $window.FindAll([Windows.Automation.TreeScope]::Descendants, $controlType)) {
            if ($control.Current.Name -match $name -and $control.Current.IsEnabled) { return $control }
        }
    }
}

function Click-Button($process, [string]$name) {
    $button = Wait-For $process { Find-Control $process ([Windows.Automation.ControlType]::Button) $name }
    $button.GetCurrentPattern([Windows.Automation.InvokePattern]::Pattern).Invoke()
}

function Start-Copy([string]$folder, [string]$log) {
    $launch = @{
        FilePath = Join-Path $folder 'rb_blitz.exe'
        WorkingDirectory = $receipt
        ArgumentList = @('--ui.fullscreen=false', '--log.file=true', ('"--log.file_name=' + $log + '"'))
        PassThru = $true
    }
    Start-Process @launch
}

function Wait-Boot($process, [string]$log) {
    Wait-For $process {
        (Test-Path -LiteralPath $log) -and
            (Select-String -LiteralPath $log -Pattern 'game data identity: Rock Band Blitz' -Quiet)
    } | Out-Null
}

function Close-Copy($process) {
    $process.Refresh()
    if (-not $process.CloseMainWindow() -or -not $process.WaitForExit(20000) -or $process.ExitCode -ne 0) {
        throw 'The portable game did not close cleanly.'
    }
}

$process = $null
try {
    if (Test-Path -LiteralPath (Join-Path $extracted 'Data')) { throw 'The ZIP contains player data.' }
    $firstLog = Join-Path $receipt 'first.log'
    $process = Start-Copy $extracted $firstLog
    Wait-For $process { Find-Control $process ([Windows.Automation.ControlType]::Button) '^Choose DLC folder$' } | Out-Null
    & $capture -ProcessId $process.Id -OutFile (Join-Path $receipt 'folders.png')
    Click-Button $process '^Continue$'
    Wait-For $process { Find-Control $process ([Windows.Automation.ControlType]::Button) '^Choose game file$' } | Out-Null
    & $capture -ProcessId $process.Id -OutFile (Join-Path $receipt 'source.png')
    Click-Button $process '^Choose game file$'
    $edit = Wait-For $process { Find-Control $process ([Windows.Automation.ControlType]::Edit) '^File name:?$' }
    $edit.GetCurrentPattern([Windows.Automation.ValuePattern]::Pattern).SetValue($source)
    Click-Button $process '^Open$'
    Wait-For $process { Find-Control $process ([Windows.Automation.ControlType]::Button) '^Play without Ultimate$' } | Out-Null
    & $capture -ProcessId $process.Id -OutFile (Join-Path $receipt 'ultimate.png')
    Click-Button $process '^Play without Ultimate$'
    Wait-Boot $process $firstLog
    foreach ($file in @('Data/game/.desktop-import-v1', 'Data/game/default.xex', 'Data/paths.toml')) {
        if (-not (Test-Path -LiteralPath (Join-Path $extracted $file) -PathType Leaf)) { throw "Missing $file" }
    }
    Close-Copy $process
    # Both absolute paths were derived inside the new receipt folder.
    [IO.Directory]::Move($extracted, $relocated)
    $warmLog = Join-Path $receipt 'warm.log'
    $process = Start-Copy $relocated $warmLog
    Wait-Boot $process $warmLog
    Close-Copy $process
    Write-Output "PORTABLE-01 passed. Logs and screenshots are in $receipt"
} finally {
    if ($process -and -not $process.HasExited) {
        $process.CloseMainWindow() | Out-Null
        if (-not $process.WaitForExit(5000)) { Stop-Process -Id $process.Id }
    }
}
