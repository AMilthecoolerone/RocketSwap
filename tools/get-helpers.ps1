<#
.SYNOPSIS
    Puts the prebuilt helper programs into assets\tools so the app can be built.

.DESCRIPTION
    The helper programs (about 1.3 GB) are not stored in git. Every RocketSwap
    release ships them inside rocketswap.zip, so this script copies the
    assets\tools folder out of a release package.

    With no arguments it downloads rocketswap.zip from the latest GitHub release.
    Pass -Zip to use a package you already have, or -From to copy the folder
    from an existing RocketSwap install.

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\get-helpers.ps1

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\get-helpers.ps1 -Zip C:\Downloads\rocketswap.zip

.EXAMPLE
    powershell -NoProfile -ExecutionPolicy Bypass -File tools\get-helpers.ps1 -From "C:\Program Files\RocketSwap"
#>
[CmdletBinding(DefaultParameterSetName = 'Download')]
param(
    [Parameter(ParameterSetName = 'Zip', Mandatory = $true)][string]$Zip,
    [Parameter(ParameterSetName = 'From', Mandatory = $true)][string]$From,
    [Parameter(ParameterSetName = 'Download')][string]$Repository = 'AC-Storm-YT/RocketSwap_data',
    [switch]$Force
)

$ErrorActionPreference = 'Stop'
Set-StrictMode -Version Latest

$root = Split-Path -Parent $PSScriptRoot
$target = Join-Path $root 'assets\tools'

if ((Test-Path $target) -and -not $Force) {
    $existing = @(Get-ChildItem -LiteralPath $target -Recurse -File -ErrorAction SilentlyContinue).Count
    if ($existing -gt 0) {
        Write-Host "assets\tools already has $existing files. Use -Force to replace them."
        exit 0
    }
}

if ($PSCmdlet.ParameterSetName -eq 'From') {
    $source = Join-Path $From 'assets\tools'
    if (-not (Test-Path $source)) { throw "No assets\tools folder found in '$From'." }
    if (Test-Path $target) { Remove-Item -LiteralPath $target -Recurse -Force }
    Copy-Item -LiteralPath $source -Destination $target -Recurse
    Write-Host "Copied helpers from $source"
    exit 0
}

$temp = $null
if ($PSCmdlet.ParameterSetName -eq 'Download') {
    [Net.ServicePointManager]::SecurityProtocol = [Net.SecurityProtocolType]::Tls12
    $release = Invoke-RestMethod "https://api.github.com/repos/$Repository/releases/latest" -Headers @{ 'User-Agent' = 'RocketSwap-get-helpers' }
    $asset = $release.assets | Where-Object { $_.name -eq 'rocketswap.zip' } | Select-Object -First 1
    if (-not $asset) { throw "Release $($release.tag_name) has no rocketswap.zip." }
    $temp = Join-Path ([IO.Path]::GetTempPath()) ("rocketswap-helpers-" + [Guid]::NewGuid().ToString('N'))
    New-Item -ItemType Directory -Path $temp | Out-Null
    $Zip = Join-Path $temp 'rocketswap.zip'
    $sizeMb = [Math]::Round($asset.size / 1MB)
    Write-Host "Downloading rocketswap.zip from $($release.tag_name) ($sizeMb MB)..."
    $ProgressPreference = 'SilentlyContinue'   # the progress bar makes large downloads very slow in PowerShell 5.1
    Invoke-WebRequest $asset.browser_download_url -OutFile $Zip -UseBasicParsing
}

try {
    $Zip = (Resolve-Path -LiteralPath $Zip).Path
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $archive = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        $entries = @($archive.Entries | Where-Object {
            $name = $_.FullName.Replace('\', '/')
            $name.StartsWith('assets/tools/', [StringComparison]::OrdinalIgnoreCase) -and $_.Name -ne ''
        })
        if ($entries.Count -eq 0) { throw "'$Zip' has no assets/tools folder. Is it a RocketSwap package?" }

        if (Test-Path $target) { Remove-Item -LiteralPath $target -Recurse -Force }
        $fullTarget = [IO.Path]::GetFullPath($target) + [IO.Path]::DirectorySeparatorChar
        foreach ($entry in $entries) {
            $relative = $entry.FullName.Replace('\', '/').Substring('assets/tools/'.Length)
            $destination = [IO.Path]::GetFullPath((Join-Path $target $relative))
            if (-not $destination.StartsWith($fullTarget, [StringComparison]::OrdinalIgnoreCase)) {
                throw "Refusing to write outside assets\tools: $($entry.FullName)"
            }
            New-Item -ItemType Directory -Force -Path (Split-Path -Parent $destination) | Out-Null
            [IO.Compression.ZipFileExtensions]::ExtractToFile($entry, $destination, $true)
        }
        Write-Host "Extracted $($entries.Count) helper files into assets\tools."
    }
    finally { $archive.Dispose() }
}
finally {
    if ($temp -and (Test-Path $temp)) { Remove-Item -LiteralPath $temp -Recurse -Force }
}
