param([Parameter(Mandatory=$true)][string]$Helper,
      [Parameter(Mandatory=$true)][string]$Fixture,
      [Parameter(Mandatory=$true)][string[]]$Archives)
$ErrorActionPreference = 'Stop'
$root = [IO.Path]::GetFullPath((Split-Path -Parent (Split-Path -Parent $PSScriptRoot)))
$fixturePath = [IO.Path]::GetFullPath($Fixture)
if (!$fixturePath.StartsWith((Join-Path $root 'build') + '\', [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Release checks require a copied fixture inside workspace/build.'
}
$helperPath = [IO.Path]::GetFullPath($Helper)
$cooked = Join-Path $fixturePath 'CookedPCConsole'
$backup = Join-Path $fixturePath 'ReleaseBackup'
$jobFile = Join-Path $fixturePath 'release-job.json'
function Run-Job($job) {
    $job | ConvertTo-Json -Depth 12 | Set-Content -LiteralPath $jobFile -Encoding UTF8
    $response = & $helperPath --config $jobFile
    if ($LASTEXITCODE -ne 0) { throw "Texture helper failed: $response" }
    $result = $response | ConvertFrom-Json
    if (!$result.success) { throw "Texture helper rejected job: $response" }
    return $result
}
function Get-PrefixHash([string]$Path,[long]$Length) {
    $stream=[IO.File]::OpenRead($Path)
    $hash=[Security.Cryptography.IncrementalHash]::CreateHash([Security.Cryptography.HashAlgorithmName]::SHA256)
    try {
        $buffer=[byte[]]::new(1024*1024)
        while($Length -gt 0) {
            $count=$stream.Read($buffer,0,[int][Math]::Min([long]$buffer.Length,$Length))
            if($count -eq 0){throw 'Original cache prefix was truncated.'}
            $hash.AppendData($buffer,0,$count)
            $Length-=$count
        }
        return [Convert]::ToHexString($hash.GetHashAndReset())
    } finally { $hash.Dispose();$stream.Dispose() }
}
$files = @('body_grain_SF.upk','Textures7.tfc')
$hashes = @{}
$lengths = @{}
foreach ($file in $files) { $hashes[$file] = (Get-FileHash -LiteralPath (Join-Path $cooked $file)).Hash }
foreach ($file in $files) { $lengths[$file] = (Get-Item -LiteralPath (Join-Path $cooked $file)).Length }
foreach ($archive in $Archives) {
    $inspection = Run-Job @{action='inspect_decal';archivePath=$archive}
    $variant = $inspection.variants[0]
    $extraction = Run-Job @{action='extract_decal';archivePath=$archive;manifestKey=$variant.ManifestKey;outputDir=(Join-Path $fixturePath 'release-extracted')}
    if ($archive.Contains('Ken') -and !$extraction.fields.chassisdiffuse) { throw 'Ken chassis lost during extraction.' }
    foreach ($route in @('archive','legacy-fields')) {
        # Deliberately provide the old owned-decal target: the helper must ignore it.
        $apply = @{action='apply';cookedDir=$cooked;backupDir=$backup;bodyId=4284;skinId=8913;targetSkinId=8913}
        if ($route -eq 'archive') { $apply.archivePath=$archive; $apply.manifestKey=$variant.ManifestKey }
        else { $apply.decalFields=$extraction.fields; $apply.diffusePath=$extraction.primaryPath }
        $result = Run-Job $apply
        if (!$result.message.Contains('No Decal')) { throw 'An owned decal was targeted.' }
        if ((Get-FileHash -LiteralPath (Join-Path $cooked $files[0])).Hash -eq $hashes[$files[0]]) { throw 'Body package was not changed.' }
        if ((Get-PrefixHash (Join-Path $cooked 'Textures7.tfc') $lengths['Textures7.tfc']) -ne $hashes['Textures7.tfc']) { throw 'Other decals lost their original shared texture bytes.' }
        Run-Job @{action='restore';cookedDir=$cooked;backupDir=$backup} | Out-Null
        foreach ($file in $files) {
            if ((Get-FileHash -LiteralPath (Join-Path $cooked $file)).Hash -ne $hashes[$file]) { throw "Restore changed original bytes: $file" }
        }
        Write-Host "PASS: protected helper $route import/apply/restore for $(Split-Path -Leaf $archive), old SkinID ignored."
    }
}
$invalid = Join-Path $fixturePath 'invalid-chassis.png'
[IO.File]::WriteAllBytes($invalid,[byte[]]@(1,2,3))
@{action='apply';cookedDir=$cooked;backupDir=$backup;bodyId=4284;skinId=8913;
  diffusePath=$extraction.primaryPath;chassisDiffusePath=$invalid} |
    ConvertTo-Json | Set-Content -LiteralPath $jobFile -Encoding UTF8
$response = & $helperPath --config $jobFile
if ($LASTEXITCODE -eq 0 -or ($response | ConvertFrom-Json).success) { throw 'Malformed chassis was accepted.' }
foreach ($file in $files) {
    if ((Get-FileHash -LiteralPath (Join-Path $cooked $file)).Hash -ne $hashes[$file]) { throw "Failed apply did not roll back $file" }
}
Write-Host 'PASS: malformed chassis rejected with exact body/cache rollback.'
