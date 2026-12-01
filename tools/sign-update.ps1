<#
.SYNOPSIS
Creates the RocketSwap update signing key and signs rocketswap.zip releases.

.DESCRIPTION
RocketSwap and its installer refuse an update package unless rocketswap.zip.sig
beside it was made with the owner's private key (ECDSA P-256 over the ZIP's
SHA-256 and the release version; format in src/update/UpdateSignature.h).

Keep the private key OUTSIDE this repository and back it up somewhere safe.
Anyone holding it can sign updates that every RocketSwap install will accept;
losing it means users must reinstall manually after a key change.

  # Once: create the key pair and write the public key into the app source.
  tools\sign-update.ps1 -GenerateKey -KeyPath D:\keys\rocketswap-update.key

  # Each release: sign the ZIP that will be uploaded (writes rocketswap.zip.sig).
  tools\sign-update.ps1 -Zip release\2.6.7\rocketswap.zip -Version 2.6.7 -KeyPath D:\keys\rocketswap-update.key

  # Game keys: sign keys.txt with a keys version (writes keys.txt.sig).
  # Use the date, and raise it every time you publish new keys.
  tools\sign-update.ps1 -KeysFile D:\keys-upload\keys\v1\keys.txt -Version 2026.11.30 -KeyPath D:\keys\rocketswap-update.key
ocketswap-update.key

  # Show the public key that belongs to a private key file.
  tools\sign-update.ps1 -ShowPublicKey -KeyPath D:\keys\rocketswap-update.key
#>
[CmdletBinding(DefaultParameterSetName = 'Sign')]
param(
    [Parameter(Mandatory, ParameterSetName = 'Generate')][switch]$GenerateKey,
    [Parameter(Mandatory, ParameterSetName = 'Show')][switch]$ShowPublicKey,
    [Parameter(Mandatory)][string]$KeyPath,
    [Parameter(Mandatory, ParameterSetName = 'Sign')][string]$Zip,
    # The game keys file (keys.txt) to sign instead of a release ZIP.
    [Parameter(Mandatory, ParameterSetName = 'SignKeys')][string]$KeysFile,
    [Parameter(Mandatory, ParameterSetName = 'Sign')]
    [Parameter(Mandatory, ParameterSetName = 'SignKeys')][ValidatePattern('^\d+(\.\d+){0,3}$')][string]$Version,
    # Defaults to <file>.sig, the name the app downloads.
    [Parameter(ParameterSetName = 'Sign')]
    [Parameter(ParameterSetName = 'SignKeys')][string]$Output = '',
    # Generate only: do not add the new public key to UpdateSigningKey.h.
    [Parameter(ParameterSetName = 'Generate')][switch]$NoSourceUpdate,
    # Sign only, for tests with a throwaway key: do not require the key to be
    # one compiled into the app.
    [Parameter(ParameterSetName = 'Sign')]
    [Parameter(ParameterSetName = 'SignKeys')][switch]$SkipEmbeddedKeyCheck
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Core
$header = 'RocketSwap update signature v1'
$keySource = Join-Path (Split-Path -Parent $PSScriptRoot) 'src\update\UpdateSigningKey.h'

function Get-RepositoryRoot {
    $directory = $PSScriptRoot
    while ($directory) {
        if (Test-Path -LiteralPath (Join-Path $directory '.git')) { return $directory }
        $parent = Split-Path -Parent $directory
        if ($parent -eq $directory) { break }
        $directory = $parent
    }
    return (Split-Path -Parent $PSScriptRoot)
}

function Resolve-FullPath([string]$path) {
    return $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($path)
}

function Assert-OutsideRepository([string]$path) {
    $full = Resolve-FullPath $path
    $root = [IO.Path]::GetFullPath((Get-RepositoryRoot)).TrimEnd('\') + '\'
    if ($full.StartsWith($root, [StringComparison]::OrdinalIgnoreCase)) {
        throw "The private key must be kept outside the repository ($root). Choose another -KeyPath."
    }
    return $full
}

function ConvertTo-Hex([byte[]]$bytes) {
    return (-join ($bytes | ForEach-Object { $_.ToString('x2') }))
}

function Get-PublicKeyHex([System.Security.Cryptography.CngKey]$key) {
    # BCRYPT_ECCPUBLIC_BLOB: 8-byte header, then X and Y (32 bytes each).
    $blob = $key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPublicBlob)
    if ($blob.Length -ne 72) { throw 'Unexpected public key format; the key must be ECDSA P-256.' }
    return ConvertTo-Hex $blob[8..71]
}

function Import-SigningKey([string]$path) {
    $full = Assert-OutsideRepository $path
    if (-not (Test-Path -LiteralPath $full)) { throw "Private key not found: $full" }
    $blob = [IO.File]::ReadAllBytes($full)
    if ($blob.Length -ne 104) { throw "$full is not a RocketSwap update signing key." }
    return [System.Security.Cryptography.CngKey]::Import(
        $blob, [System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
}

function Get-EmbeddedPublicKeys {
    $text = [IO.File]::ReadAllText($keySource)
    return @([regex]::Matches($text, '"([0-9a-fA-F]{128})"') | ForEach-Object { $_.Groups[1].Value.ToLowerInvariant() })
}

function Get-Sha256([byte[]]$bytes) {
    $sha = [System.Security.Cryptography.SHA256]::Create()
    try { return $sha.ComputeHash($bytes) } finally { $sha.Dispose() }
}

if ($GenerateKey) {
    $full = Assert-OutsideRepository $KeyPath
    if (Test-Path -LiteralPath $full) { throw "$full already exists. Refusing to overwrite a signing key." }
    $parameters = New-Object System.Security.Cryptography.CngKeyCreationParameters
    $parameters.ExportPolicy = [System.Security.Cryptography.CngExportPolicies]::AllowPlaintextExport
    $key = [System.Security.Cryptography.CngKey]::Create(
        [System.Security.Cryptography.CngAlgorithm]::ECDsaP256, [NullString]::Value, $parameters)
    try {
        $private = $key.Export([System.Security.Cryptography.CngKeyBlobFormat]::EccPrivateBlob)
        $publicHex = Get-PublicKeyHex $key
    } finally { $key.Dispose() }
    $directory = Split-Path -Parent $full
    if ($directory -and -not (Test-Path -LiteralPath $directory)) { New-Item -ItemType Directory -Path $directory | Out-Null }
    [IO.File]::WriteAllBytes($full, $private)
    # Only the current user may read the key file.
    & icacls.exe $full /inheritance:r /grant:r "$($env:USERDOMAIN)\$($env:USERNAME):(R,W,D)" | Out-Null
    if ($LASTEXITCODE -ne 0) { Write-Warning "Could not restrict access to $full; protect it manually." }
    [IO.File]::WriteAllText("$full.pub.txt", "$publicHex`n", (New-Object Text.UTF8Encoding $false))
    if (-not $NoSourceUpdate) {
        $text = [IO.File]::ReadAllText($keySource)
        $pattern = '(?s)(kUpdateSigningPublicKeys\[\] = \{\r?\n)(.*?)(\r?\n\};)'
        $match = [regex]::Match($text, $pattern)
        if (-not $match.Success) { throw "Could not find the key list in $keySource." }
        $newline = if ($text.Contains("`r`n")) { "`r`n" } else { "`n" }
        $entries = @($match.Groups[2].Value -split '\r?\n' | Where-Object { $_ -match '"[0-9a-fA-F]{128}"' })
        $entries += "    `"$publicHex`",  // added $(Get-Date -Format yyyy-MM-dd)"
        $replacement = $match.Groups[1].Value + ($entries -join $newline) + $match.Groups[3].Value
        $text = $text.Substring(0, $match.Index) + $replacement + $text.Substring($match.Index + $match.Length)
        [IO.File]::WriteAllText($keySource, $text, (New-Object Text.UTF8Encoding $false))
        Write-Host "Added the public key to $keySource. Rebuild and ship that build before signing releases with this key."
    }
    Write-Host "Private key: $full (keep it secret, back it up, never commit it)"
    Write-Host "Public key:  $publicHex"
    return
}

$key = Import-SigningKey $KeyPath
try {
    $publicHex = Get-PublicKeyHex $key
    if ($ShowPublicKey) { Write-Output $publicHex; return }
    if (-not $SkipEmbeddedKeyCheck -and (Get-EmbeddedPublicKeys) -notcontains $publicHex) {
        throw "This key's public key is not in $keySource, so RocketSwap would reject the signature. " +
              'Run -GenerateKey (or add the key) and rebuild first.'
    }
    # Must match rs::update::CanonicalSignedText byte for byte (see SignedFileFormat).
    if ($KeysFile) {
        $zipPath = (Resolve-Path -LiteralPath $KeysFile).ProviderPath
        $signedHeader = 'RocketSwap keys signature v1'; $signedName = 'keys.txt'
    } else {
        $zipPath = (Resolve-Path -LiteralPath $Zip).ProviderPath
        $signedHeader = $header; $signedName = 'rocketswap.zip'
    }
    $sha256 = (Get-FileHash -LiteralPath $zipPath -Algorithm SHA256).Hash.ToLowerInvariant()
    $signed = "$signedHeader`nfile: $signedName`nversion: $Version`nsha256: $sha256`n"
    $digest = Get-Sha256 ([Text.Encoding]::ASCII.GetBytes($signed))
    $ecdsa = New-Object System.Security.Cryptography.ECDsaCng($key)
    try {
        $signature = $ecdsa.SignHash($digest)
        if ($signature.Length -ne 64 -or -not $ecdsa.VerifyHash($digest, $signature)) {
            throw 'The new signature did not verify.'
        }
    } finally { $ecdsa.Dispose() }
    $Output = if ($Output) { Resolve-FullPath $Output } else { "$zipPath.sig" }
    [IO.File]::WriteAllText($Output,
        $signed + 'signature: ' + (ConvertTo-Hex $signature) + "`n", (New-Object Text.UTF8Encoding $false))
    Write-Host "Signed $zipPath for version $Version"
    Write-Host "Signature: $Output (upload it beside $signedName)"
} finally { $key.Dispose() }
