$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$fixture = Join-Path $root ('build/repair-audit-test-' + [guid]::NewGuid().ToString('N'))
$assets = Join-Path $fixture 'assets'
$helper = Join-Path $assets 'tools/title-proxy/RocketSwap.TitleProxyHost.dll'
$archive = Join-Path $assets 'repair/helpers.zip'
$script = Join-Path $PSScriptRoot 'build-release-repair.ps1'
New-Item -ItemType Directory -Path (Split-Path -Parent $helper) -Force | Out-Null
function Expect-Rejected([scriptblock]$Action, [string]$Expected) {
    $message = ''
    try { & $Action } catch { $message = $_.Exception.Message }
    if (-not $message.Contains($Expected)) { throw "Expected rejection '$Expected', got '$message'" }
}
# Deliberately different fixture bytes model pre/post-obfuscation payloads.
[IO.File]::WriteAllText($helper, 'development fixture')
& $script -AssetsRoot $assets
[IO.File]::WriteAllText($helper, 'protected fixture')
Expect-Rejected { & $script -AssetsRoot $assets -VerifyOnly } 'differs from staged runtime'
& $script -AssetsRoot $assets
& $script -AssetsRoot $assets -VerifyOnly
$validHash = (Get-FileHash $archive).Hash
$source = Join-Path $assets 'tools/title-proxy/leak.cs'
[IO.File]::WriteAllText($source, 'source fixture')
Expect-Rejected { & $script -AssetsRoot $assets } 'source/debug artifact'
if ((Get-FileHash $archive).Hash -ne $validHash) { throw 'Failed audit replaced the original archive.' }
Remove-Item -LiteralPath $source
foreach ($kind in @('extra','duplicate','missing','traversal')) {
    & $script -AssetsRoot $assets
    $zip = [IO.Compression.ZipFile]::Open($archive, [IO.Compression.ZipArchiveMode]::Update)
    try {
        if ($kind -eq 'missing') { $zip.GetEntry('title-proxy/RocketSwap.TitleProxyHost.dll').Delete() }
        elseif ($kind -eq 'duplicate') { $null = $zip.CreateEntry('title-proxy/RocketSwap.TitleProxyHost.dll') }
        elseif ($kind -eq 'traversal') { $null = $zip.CreateEntry('../leaked.dll') }
        else { $null = $zip.CreateEntry('unprotected.dll') }
    } finally { $zip.Dispose() }
    $expected = if ($kind -eq 'missing') { 'missing staged runtime' } else { 'unexpected or duplicate' }
    Expect-Rejected { & $script -AssetsRoot $assets -VerifyOnly } $expected
}
& $script -AssetsRoot $assets
# The archive names its release; verification for another release or build,
# or an archive without the release file, is rejected.
$zip = [IO.Compression.ZipFile]::OpenRead($archive)
try {
    $reader = [IO.StreamReader]::new($zip.GetEntry('repair-release.json').Open())
    try { $recorded = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
} finally { $zip.Dispose() }
$cmakeVersion = [regex]::Match((Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw),
    'project\s*\(\s*RocketSwap\s+VERSION\s+(\d+\.\d+\.\d+)').Groups[1].Value
if ($recorded.schema -ne 1 -or $recorded.version -ne $cmakeVersion -or $recorded.buildId -ne '') {
    throw "Release file does not name this public build: $($recorded | ConvertTo-Json -Compress)"
}
Expect-Rejected { & $script -AssetsRoot $assets -Version '2.6.2' -VerifyOnly } 'release does not match'
Expect-Rejected { & $script -AssetsRoot $assets -BuildId "$cmakeVersion-qa.1" -VerifyOnly } 'release does not match'
& $script -AssetsRoot $assets -BuildId "$cmakeVersion-qa.1"
& $script -AssetsRoot $assets -BuildId "$cmakeVersion-qa.1" -VerifyOnly
Expect-Rejected { & $script -AssetsRoot $assets -VerifyOnly } 'release does not match'
$zip = [IO.Compression.ZipFile]::Open($archive, [IO.Compression.ZipArchiveMode]::Update)
try { $zip.GetEntry('repair-release.json').Delete() } finally { $zip.Dispose() }
Expect-Rejected { & $script -AssetsRoot $assets -VerifyOnly } 'exactly one repair-release.json'
[IO.File]::WriteAllText((Join-Path $assets 'tools/repair-release.json'), '{}')
Expect-Rejected { & $script -AssetsRoot $assets } 'reserved name'
Remove-Item -LiteralPath (Join-Path $assets 'tools/repair-release.json')
& $script -AssetsRoot $assets
Write-Host 'PASS: stale DLL rejected; rebuilt bytes match; source rejected without replacing valid ZIP; extra/duplicate/missing/traversal entries rejected; release file written, checked and reserved.'
Write-Host "Test fixtures retained at $fixture"
