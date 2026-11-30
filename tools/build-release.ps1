param(
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = '2.6.7',
    [string]$PrivateBuildId = '',
    [switch]$SkipManagedProtection,
    [string]$CertificatePath = '',
    [string]$CertificatePassword = '',
    # Optional: the update signing private key (kept outside the repository).
    # When given, the portable folder is zipped to rocketswap.zip and signed
    # as rocketswap.zip.sig, ready to upload to the GitHub release.
    [string]$UpdateSigningKeyPath = ''
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot

$keySource = Join-Path $root 'src\update\UpdateSigningKey.h'
if ([IO.File]::ReadAllText($keySource) -notmatch '"[0-9a-fA-F]{128}"') {
    Write-Warning ('No update signing public key is configured in src\update\UpdateSigningKey.h. ' +
        'This build will refuse every update. See RELEASE.md, "Signing update packages".')
}

# Keep the historical command name as a compatibility entry point. There is
# now only one release pipeline, and it always produces a directly launchable
# RocketSwap.exe folder rather than an installer wizard.
& (Join-Path $PSScriptRoot 'build-production.ps1') `
    -Version $Version `
    -PrivateBuildId $PrivateBuildId `
    -SkipManagedProtection:$SkipManagedProtection `
    -CertificatePath $CertificatePath `
    -CertificatePassword $CertificatePassword

if (-not $?) { throw 'Portable release build failed.' }

if ($UpdateSigningKeyPath) {
    $displayVersion = if ($PrivateBuildId) { $PrivateBuildId } else { $Version }
    $release = Join-Path $root "release\$Version"
    $portableName = if ($PrivateBuildId) { "RocketSwap-$Version-$($PrivateBuildId.Substring($Version.Length + 1))" } else { "RocketSwap-$Version" }
    $portable = Join-Path $release $portableName
    if (-not (Test-Path -LiteralPath (Join-Path $portable 'RocketSwap.exe'))) {
        throw "The portable folder $portable was not found."
    }
    # GitHub assets must be named rocketswap.zip / rocketswap.zip.sig, so each
    # build gets its own upload folder.
    $upload = Join-Path $release "upload-$displayVersion"
    New-Item -ItemType Directory -Force -Path $upload | Out-Null
    $zip = Join-Path $upload 'rocketswap.zip'
    Remove-Item -LiteralPath $zip, "$zip.sig" -Force -ErrorAction SilentlyContinue
    Add-Type -AssemblyName System.IO.Compression, System.IO.Compression.FileSystem
    # The folder's contents go at the ZIP root, as the updater expects. Entries
    # are added one by one because Windows PowerShell's CreateFromDirectory
    # writes backslashes into entry names.
    $archive = [IO.Compression.ZipFile]::Open($zip, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($file in Get-ChildItem -LiteralPath $portable -Recurse -File -Force) {
            $name = $file.FullName.Substring($portable.Length + 1).Replace('\', '/')
            [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $file.FullName, $name,
                [IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    } finally { $archive.Dispose() }
    & (Join-Path $PSScriptRoot 'sign-update.ps1') -Zip $zip -Version $Version -KeyPath $UpdateSigningKeyPath
    if (-not $?) { throw 'Signing the update package failed.' }
    Write-Host "Upload both files to the v$Version GitHub release: $zip and $zip.sig"
}
