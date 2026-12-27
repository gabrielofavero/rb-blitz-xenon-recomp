# SPDX-License-Identifier: GPL-2.0-only
[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Title,
    [Parameter(Mandatory)][string]$Message
)

try {
    $destination = $env:NTFY_URL
    if ($null -eq $destination) {
        $config = Join-Path (Split-Path -Parent $PSScriptRoot) '.env'
        if (Test-Path -LiteralPath $config -PathType Leaf) {
            foreach ($line in (Get-Content -LiteralPath $config -Encoding UTF8 -ErrorAction Stop)) {
                if ($line -match '^\s*NTFY_URL\s*=\s*(.*?)\s*$') {
                    $destination = $Matches[1].Trim('"', "'")
                }
            }
        }
    }
    if ([string]::IsNullOrWhiteSpace($destination)) { return }
    if ($destination -match '^/[\w-]+$') { $destination = "https://ntfy.sh$destination" }
    $uri = $null
    if (-not [uri]::TryCreate($destination, [UriKind]::Absolute, [ref]$uri) -or
        $uri.Scheme -notin 'http', 'https' -or $uri.AbsolutePath -notmatch '^/[\w-]+$' -or
        $uri.Query -or $uri.Fragment -or $uri.UserInfo) {
        throw 'Invalid ntfy topic URL.'
    }
    if ([Text.Encoding]::UTF8.GetByteCount($Title) -gt 1024 -or
        [Text.Encoding]::UTF8.GetByteCount($Message) -gt 4096) {
        throw 'The ntfy title or message exceeds the byte limit.'
    }
    $payload = @{ topic = $uri.AbsolutePath.Substring(1); title = $Title; message = $Message } | ConvertTo-Json -Compress
    $null = Invoke-RestMethod -Uri $uri.GetLeftPart([UriPartial]::Authority) -Method Post `
        -ContentType 'application/json; charset=utf-8' -Body ([Text.Encoding]::UTF8.GetBytes($payload)) `
        -TimeoutSec 5 -MaximumRedirection 0 -ErrorAction Stop
    Write-Verbose 'ntfy notification sent.'
} catch {
    Write-Warning 'Could not send the ntfy notification. Check NTFY_URL, connectivity, and message size.' -WarningAction Continue
}
