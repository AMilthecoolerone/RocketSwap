param([string]$AssetsRoot = (Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'assets'))
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Push-Location $root
try {
    python -m PyInstaller --noconfirm --onedir --name reward_level --paths tools/CarColorsRuntime --paths tools/menu-ticker-runtime --distpath build/from-2.0-source/reward-runtime --workpath build/from-2.0-source/reward-work --specpath tools/RankRewardRuntime tools/RankRewardRuntime/reward_level.py
    if ($LASTEXITCODE) { throw 'Reward renderer build failed' }
    $destination = Join-Path $AssetsRoot 'tools/rank/reward'
    New-Item -ItemType Directory $destination -Force | Out-Null
    Copy-Item build/from-2.0-source/reward-runtime/reward_level/* $destination -Recurse -Force
} finally { Pop-Location }
