param([Parameter(Mandatory=$true)][string]$Assets)
$ErrorActionPreference = 'Stop'
foreach ($helper in @('rank/RocketSwap.RankSpoofBridge', 'title-proxy/RocketSwap.TitleProxyHost')) {
    $config = Get-Content -LiteralPath (Join-Path $Assets "tools/$helper.runtimeconfig.json") -Raw | ConvertFrom-Json
    if (!$config.runtimeOptions.includedFrameworks -or $config.runtimeOptions.framework) {
        throw "Helper is not self-contained: $helper. Publish with -r win-x64 --self-contained true."
    }
}
foreach ($required in @('tools\rank\backend\rank_spoof.exe', 'tools\rank\backend\keys.txt', 'tools\rank\backend\texconv.exe', 'tools\rank\reward\reward_level.exe')) {
    $dependency = Join-Path $Assets $required
    if (!(Test-Path -LiteralPath $dependency -PathType Leaf) -or (Get-Item -LiteralPath $dependency).Length -eq 0) {
        throw "Missing rank preparation dependency: $required"
    }
}
foreach ($required in @('tools\save-data\RocketSwap.SaveDataBridge.exe','tools\title-proxy\RocketSwap.TitleProxyHost.dll', 'tools\rocketswap-textures\RocketSwap.Textures.exe', 'tools\rocketswap-textures\RocketSwap.Textures.dll', 'tools\custom-textures\runtime\rocketswap_custom_texture_injector.exe', 'tools\input-overlay\RocketSwap.InputOverlayBridge.exe', 'tools\menu-ticker\GFxShell_SF.upk')) {
    if (!(Test-Path -LiteralPath (Join-Path $Assets $required))) { throw "Missing required runtime: $required" }
}
foreach ($required in @('tools\name-spoof\RocketSwap.NameSpoofBridge.exe',
                       'tools\native-avatar\runtime\RocketSwap.NativeAvatar\RocketSwap.NativeAvatar.exe')) {
    if (!(Test-Path -LiteralPath (Join-Path $Assets $required) -PathType Leaf)) {
        throw "Missing required native cosmetics/name runtime: $required"
    }
}
$invalid = @()
foreach ($file in Get-ChildItem -LiteralPath $Assets -File -Recurse) {
    if ($file.Extension -notin @('.exe','.dll')) { continue }
    $stream = [System.IO.File]::OpenRead($file.FullName)
    try { if ($stream.ReadByte() -ne 77 -or $stream.ReadByte() -ne 90) { $invalid += $file.FullName } }
    finally { $stream.Dispose() }
}
if ($invalid.Count) { throw ('Incomplete Windows binaries (possibly Git LFS pointers): ' + ($invalid -join ', ')) }
Write-Host 'Runtime validation passed: all executable and DLL files contain Windows binary headers.'

# Execute the frozen helper, not development Python. Exercise the actual shipped
# shell (including the ticker patch) from an unrelated working directory.
$assetsPath = (Resolve-Path -LiteralPath $Assets).Path
$rewardExe = Join-Path $assetsPath 'tools/rank/reward/reward_level.exe'
$shell = Join-Path $assetsPath 'tools/menu-ticker/GFxShell_SF.upk'
$keys = Join-Path $assetsPath 'tools/custom-textures/keys.txt'
$smoke = Join-Path ([IO.Path]::GetTempPath()) ('RocketSwap-release-test-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $smoke | Out-Null
function Get-RuntimeHash([string]$Path) {
    $stream = [IO.File]::OpenRead($Path)
    $sha = [Security.Cryptography.SHA256]::Create()
    try { return [BitConverter]::ToString($sha.ComputeHash($stream)) }
    finally { $sha.Dispose(); $stream.Dispose() }
}
$sourceHash = Get-RuntimeHash $shell
Push-Location $smoke
try {
    foreach ($level in @(0, 8)) {
        $output = Join-Path $smoke "reward-$level.upk"
        & $rewardExe --input $shell --output $output --keys $keys --level $level --wins 10
        if ($LASTEXITCODE -ne 0 -or !(Test-Path -LiteralPath $output)) {
            throw "Packaged season-reward helper failed for level $level. Do not publish this build."
        }
    }
    if ((Get-RuntimeHash $shell) -ne $sourceHash) { throw 'Reward test changed its source package.' }
    Write-Host 'Packaged season-reward smoke tests passed (levels 0 and 8, wins 10).'
} finally {
    Pop-Location
    # Only files produced by this test are removed; never touch game/user files.
    foreach ($level in @(0, 8)) {
        $output = Join-Path $smoke "reward-$level.upk"
        if (Test-Path -LiteralPath $output) { Remove-Item -LiteralPath $output -Force }
    }
    Remove-Item -LiteralPath $smoke
}
