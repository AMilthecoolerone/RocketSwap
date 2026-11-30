param([string]$AssetsRoot = (Join-Path (Split-Path $PSScriptRoot -Parent) 'assets'))
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
Push-Location $root
try {
    python -m PyInstaller --noconfirm --distpath build/feature-runtime/car-colors --workpath build/feature-runtime/car-colors-work tools/CarColorsRuntime/rocketswap_car_colors_patcher.spec
    if ($LASTEXITCODE -ne 0) { throw 'Car-color runtime build failed.' }
    $destination = Join-Path $AssetsRoot 'tools/car-colors/runtime'
    New-Item -ItemType Directory -Path $destination -Force | Out-Null
    Copy-Item 'build/feature-runtime/car-colors/rocketswap_car_colors_patcher/*' $destination -Recurse -Force
} finally { Pop-Location }
