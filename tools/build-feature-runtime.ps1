param([string]$AssetsRoot = (Join-Path (Split-Path $PSScriptRoot -Parent) 'assets'))
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
function Copy-FeatureRuntime([string]$Output, [string]$Destination) {
    foreach ($file in Get-ChildItem -LiteralPath $Output -Recurse -File) {
        $relative = $file.FullName.Substring($Output.TrimEnd('\','/').Length + 1)
        $target = Join-Path $Destination $relative
        New-Item -ItemType Directory -Path (Split-Path -Parent $target) -Force | Out-Null
        # Unchanged framework DLLs may be temporarily memory-mapped by Windows.
        # There is no need to overwrite identical bytes on repeated builds.
        if ((Test-Path -LiteralPath $target -PathType Leaf) -and
            (Get-FileHash -LiteralPath $target).Hash -eq (Get-FileHash -LiteralPath $file.FullName).Hash) {
            continue
        }
        for ($attempt = 0; ; $attempt++) {
            try { Copy-Item -LiteralPath $file.FullName -Destination $target -Force; break }
            catch {
                if ($attempt -ge 9) { throw }
                Start-Sleep -Milliseconds 500
            }
        }
    }
}
Push-Location $root
try {
    python -m unittest discover -s (Join-Path $PSScriptRoot 'SaveDataBridge') -p 'test_*.py' -v
    if ($LASTEXITCODE -ne 0) { throw 'Inventory/session recovery contracts failed.' }
    dotnet run --project (Join-Path $PSScriptRoot 'package-layout-tests/Tests.csproj') -c Release -- (Join-Path $root 'build/package-layout-contract-fixture')
    if ($LASTEXITCODE -ne 0) { throw 'Painted package format contracts failed.' }
    dotnet run --project (Join-Path $PSScriptRoot 'live-spawn-tests/LiveSpawnTests.csproj') -c Release
    if ($LASTEXITCODE -ne 0) { throw 'Spawned item/title delivery and match refresh contracts failed.' }
    foreach ($contract in @(
        'certificate-policy-tests/CertificatePolicy.Tests.csproj',
        'certificate-identity-tests/CertificateIdentity.Tests.csproj',
        'name-spoof-tests/NameSpoof.Tests.csproj',
        'name-spoof-tests/SessionLease.Tests.csproj',
        'name-proxy-equivalence-tests/NameProxyEquivalence.Tests.csproj'
    )) {
        dotnet run --project (Join-Path $PSScriptRoot $contract) -c Release
        if ($LASTEXITCODE -ne 0) { throw "Name/certificate contract failed: $contract" }
    }
    & (Join-Path $PSScriptRoot 'native-cosmetics/build-runtime.ps1') -AssetsRoot $AssetsRoot
    if (-not $?) { throw 'Native cosmetics runtime build failed.' }
    # Build the swap bridge from source too. Otherwise portable releases keep
    # shipping the old bundled EXE even after transaction/recovery fixes.
    $swapOutput = Join-Path $root 'build/feature-runtime/swapper'
    dotnet publish (Join-Path $PSScriptRoot 'SwapperBridge/SwapperBridge.csproj') -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=None -p:DebugSymbols=false -o $swapOutput -v quiet /clp:ErrorsOnly
    if ($LASTEXITCODE -ne 0) { throw 'Swap runtime build failed.' }
    $swapDestination = Join-Path $AssetsRoot 'tools/swapper'
    New-Item -ItemType Directory -Path $swapDestination -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $swapOutput 'RocketSwap.SwapperBridge.exe') -Destination $swapDestination -Force
    # The input overlay has the same problem: its fixes only ship when it is rebuilt.
    $overlayOutput = Join-Path $root 'build/feature-runtime/input-overlay'
    dotnet publish (Join-Path $PSScriptRoot 'InputOverlayBridge/InputOverlayBridge.csproj') -c Release -r win-x64 --self-contained true -p:PublishSingleFile=true -p:IncludeNativeLibrariesForSelfExtract=true -p:DebugType=None -p:DebugSymbols=false -o $overlayOutput -v quiet /clp:ErrorsOnly
    if ($LASTEXITCODE -ne 0) { throw 'Input overlay runtime build failed.' }
    $overlayDestination = Join-Path $AssetsRoot 'tools/input-overlay'
    New-Item -ItemType Directory -Path $overlayDestination -Force | Out-Null
    Copy-Item -LiteralPath (Join-Path $overlayOutput 'RocketSwap.InputOverlayBridge.exe') -Destination $overlayDestination -Force
    & (Join-Path $PSScriptRoot 'RankRewardRuntime/build.ps1') -AssetsRoot $AssetsRoot
    if (-not $?) { throw 'Season-reward runtime build failed.' }
    & (Join-Path $PSScriptRoot 'build-car-colors.ps1') -AssetsRoot $AssetsRoot
    if (-not $?) { throw 'Car-color runtime build failed.' }
    foreach ($feature in @(
        @('RankSpoofBridge/RankSpoofBridge.csproj', 'rank'),
        @('TitleProxyHost/TitleProxyHost.csproj', 'title-proxy'),
        @('NameSpoofBridge/NameSpoofBridge.csproj', 'name-spoof'),
        @('RocketSwapTextureBridge/RocketSwapTextureBridge.csproj', 'rocketswap-textures')
    )) {
        $output = Join-Path $root ('build/feature-runtime/' + $feature[1])
        dotnet publish (Join-Path $PSScriptRoot $feature[0]) -c Release -r win-x64 --self-contained true -p:DebugType=None -p:DebugSymbols=false -o $output -v quiet /clp:ErrorsOnly
        if ($LASTEXITCODE -ne 0) { throw "Helper build failed: $($feature[1])" }
        $destination = Join-Path $AssetsRoot ('tools/' + $feature[1])
        New-Item -ItemType Directory -Path $destination -Force | Out-Null
        Copy-FeatureRuntime $output $destination
    }
    $saveSpec = 'tools/SaveDataBridge/pyi-spec/RocketSwap.SaveDataBridge.spec'
    $saveDist = 'build/feature-runtime/save-data'
    python -m PyInstaller --noconfirm --clean --distpath $saveDist --workpath 'build/feature-runtime/save-data-work' $saveSpec
    if ($LASTEXITCODE -ne 0) { throw 'Save-data runtime build failed.' }
    $saveHelper = Join-Path $saveDist 'RocketSwap.SaveDataBridge.exe'
    if (-not (Test-Path -LiteralPath $saveHelper -PathType Leaf)) { throw 'Save-data runtime was not produced.' }
    $saveHelp = & $saveHelper --help
    if ($LASTEXITCODE -ne 0 -or ($saveHelp -join ' ') -notmatch '--register-only') {
        throw 'Save-data runtime is missing launch-scoped inventory registration.'
    }
    if (($saveHelp -join ' ') -notmatch '--restore-session' -or ($saveHelp -join ' ') -notmatch '--watch-session' -or
        ($saveHelp -join ' ') -notmatch '--prepare-session') {
        throw 'Save-data runtime is missing normal-play session recovery.'
    }
    python (Join-Path $PSScriptRoot 'SaveDataBridge/test_frozen_watchdog.py') $saveHelper
    if ($LASTEXITCODE -ne 0) { throw 'Frozen session recovery watchdog failed.' }
    python (Join-Path $PSScriptRoot 'SaveDataBridge/test_frozen_inventory.py') $saveHelper
    if ($LASTEXITCODE -ne 0) { throw 'Frozen inventory launch/cleanup contracts failed.' }
    python (Join-Path $PSScriptRoot 'SaveDataBridge/test_frozen_presets.py') $saveHelper
    if ($LASTEXITCODE -ne 0) { throw 'Frozen preset cleanup/replay contracts failed.' }
    Copy-Item -LiteralPath $saveHelper -Destination (Join-Path $AssetsRoot 'tools/save-data/RocketSwap.SaveDataBridge.exe') -Force
    python -m PyInstaller --noconfirm --distpath build/feature-runtime/python --workpath build/feature-runtime/python-work tools/custom-texture-runtime/texture-runtime.spec
    if ($LASTEXITCODE -ne 0) { throw 'Custom texture runtime build failed.' }
    Copy-Item 'build/feature-runtime/python/rocketswap_custom_texture_injector/*' (Join-Path $AssetsRoot 'tools/custom-textures/runtime') -Recurse -Force
    python -m PyInstaller --noconfirm --distpath build/feature-runtime/menu-customization --workpath build/feature-runtime/menu-customization-work tools/MenuCustomization/menu-customization.spec
    if ($LASTEXITCODE -ne 0) { throw 'Menu customization runtime build failed.' }
    $menuDestination = Join-Path $AssetsRoot 'tools/menu-customization/runtime'
    New-Item -ItemType Directory -Path $menuDestination -Force | Out-Null
    Copy-Item 'build/feature-runtime/menu-customization/rocketswap_menu_customization/*' $menuDestination -Recurse -Force
    python -m PyInstaller --noconfirm --clean --onedir --name intro_logo_patcher --distpath build/feature-runtime/intro-logo --workpath build/feature-runtime/intro-logo-work --specpath build/feature-runtime/intro-logo-work --paths tools/custom-texture-runtime/Backend --exclude-module tkinter --exclude-module numpy tools/custom-texture-runtime/Backend/intro_logo_patcher.py
    if ($LASTEXITCODE -ne 0) { throw 'Intro logo patcher runtime build failed.' }
    $introDestination = Join-Path $AssetsRoot 'tools/intro-logo'
    if (Test-Path -LiteralPath $introDestination) { Remove-Item -LiteralPath $introDestination -Recurse -Force }
    New-Item -ItemType Directory -Path $introDestination -Force | Out-Null
    Copy-Item 'build/feature-runtime/intro-logo/intro_logo_patcher/*' $introDestination -Recurse -Force
} finally { Pop-Location }
