$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    python -m unittest discover -s tools\SaveDataBridge -p 'test_*.py' -v
    if ($LASTEXITCODE) { throw 'Save-discovery tests failed' }
    dotnet run --project tools\live-spawn-tests\LiveSpawnTests.csproj -c Release
    if ($LASTEXITCODE) { throw 'Live spawning tests failed' }
    dotnet publish tools\TitleProxyHost\TitleProxyHost.csproj -c Release -r win-x64 --self-contained true -o build\from-2.0-source\title-runtime
    if ($LASTEXITCODE) { throw 'Title runtime build failed' }
    python -m PyInstaller --noconfirm --distpath build\from-2.0-source\save-runtime --workpath build\from-2.0-source\save-pyinstaller tools\SaveDataBridge\RocketSwap.SaveDataBridge.spec
    if ($LASTEXITCODE) { throw 'Save helper build failed' }
    Copy-Item -Path build\from-2.0-source\title-runtime\* -Destination assets\tools\title-proxy -Recurse -Force
    Copy-Item -LiteralPath build\from-2.0-source\save-runtime\RocketSwap.SaveDataBridge.exe -Destination assets\tools\save-data\RocketSwap.SaveDataBridge.exe -Force
    $vs = @('C:\Program Files\Microsoft Visual Studio\18\Community','C:\Program Files\Microsoft Visual Studio\2022\Community') | Where-Object { Test-Path (Join-Path $_ 'Common7\Tools\Launch-VsDevShell.ps1') } | Select-Object -First 1
    if (!$vs) { throw 'Visual Studio C++ build tools are required' }
    & (Join-Path $vs 'Common7\Tools\Launch-VsDevShell.ps1') -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    $ninja = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
    & $cmake -S . -B build\from-2.0-source -G Ninja -DCMAKE_BUILD_TYPE=Release "-DCMAKE_MAKE_PROGRAM=$ninja"
    if ($LASTEXITCODE) { throw 'Configure failed' }
    cl.exe /nologo /EHsc /std:c++20 /I src /I third_party\json\single_include tools\inventory-errors-test.cpp /Fe:build\from-2.0-source\inventory-errors-test.exe /Fo:build\from-2.0-source\inventory-errors-test.obj
    if ($LASTEXITCODE) { throw 'Error-test compilation failed' }
    & .\build\from-2.0-source\inventory-errors-test.exe
    if ($LASTEXITCODE) { throw 'Error tests failed' }
    & $cmake --build build\from-2.0-source --clean-first --target RocketSwap RocketSwapUpdateBootstrap RocketSwapLegacyLauncher
    if ($LASTEXITCODE) { throw 'Native build failed' }
    & "$PSScriptRoot\verify-runtime.ps1" -Assets "$root\build\from-2.0-source\bin\assets"
    Write-Host "Ready: $root\build\from-2.0-source\bin\RocketSwap.exe"
} finally { Pop-Location }
