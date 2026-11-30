param(
    [Parameter(Mandatory = $true)][string]$Payload,
    [Parameter(Mandatory = $true)][ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version,
    [string]$OutputDirectory = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$script = Join-Path $PSScriptRoot "RocketSwapInstaller.nsi"
$icon = Join-Path $root "assets\images\app.ico"
$makensis = "C:\Program Files (x86)\NSIS\makensis.exe"
$payloadPath = [System.IO.Path]::GetFullPath($Payload)
if ([string]::IsNullOrWhiteSpace($OutputDirectory)) {
    $OutputDirectory = Join-Path $root "release\$Version"
}
$outputDirectoryPath = [System.IO.Path]::GetFullPath($OutputDirectory)
$output = Join-Path $outputDirectoryPath "RocketSwap-Setup-$Version.exe"
$fileVersion = "$Version.0"

foreach ($required in @($payloadPath, $script, $icon, $makensis)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required installer input is missing: $required" }
}
New-Item -ItemType Directory -Path $outputDirectoryPath -Force | Out-Null

& $makensis "/DPAYLOAD=$payloadPath" "/DOUTPUT=$output" "/DBRAND_ICON=$icon" `
    "/DVERSION=$Version" "/DFILE_VERSION=$fileVersion" $script
if ($LASTEXITCODE -ne 0) { throw "NSIS failed with exit code $LASTEXITCODE" }

$file = Get-Item -LiteralPath $output
$hash = Get-FileHash -Algorithm SHA256 -LiteralPath $output
[pscustomobject]@{ Installer = $file.FullName; Size = $file.Length; SHA256 = $hash.Hash.ToLowerInvariant() }
