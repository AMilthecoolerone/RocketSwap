$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    dotnet publish tools/RocketSwapTextureBridge/RocketSwapTextureBridge.csproj -c Release -r win-x64 --self-contained true -o build/from-2.0-source/texture-runtime
    if ($LASTEXITCODE) { throw 'Texture bridge build failed' }
    python -m PyInstaller --noconfirm --distpath build/from-2.0-source/texture-python --workpath build/from-2.0-source/texture-python-work tools/custom-texture-runtime/texture-runtime.spec
    if ($LASTEXITCODE) { throw 'Texture helper build failed' }
    python tools/custom-texture-runtime/test_port_safety.py -v
    if ($LASTEXITCODE) { throw 'Texture safety tests failed' }
    Copy-Item -Path build/from-2.0-source/texture-runtime/* -Destination assets/tools/rocketswap-textures -Recurse -Force
    Copy-Item -Path build/from-2.0-source/texture-python/rocketswap_custom_texture_injector/* -Destination assets/tools/custom-textures/runtime -Recurse -Force
    & "$PSScriptRoot/verify-runtime.ps1" -Assets "$root/assets"
    # Replace the repair archive only after the new one is complete.
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $staged = Join-Path $root ('build/from-2.0-source/helpers-' + [guid]::NewGuid().ToString('N') + '.zip')
    [System.IO.Compression.ZipFile]::CreateFromDirectory((Join-Path $root 'assets/tools'), $staged, [System.IO.Compression.CompressionLevel]::Fastest, $false)
    # Full Repair refuses an archive without repair-release.json naming this
    # build (see src/backend/RepairArchive.h). This development build is public
    # unless its CMake cache says otherwise.
    if ((Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw) -notmatch '(?s)project\s*\(\s*RocketSwap\s+VERSION\s+(\d+\.\d+\.\d+)') {
        throw 'Could not read the RocketSwap version from CMakeLists.txt.'
    }
    $version = $Matches[1]
    $buildId = ''
    $cache = Join-Path $root 'build/from-2.0-source/CMakeCache.txt'
    if ((Test-Path -LiteralPath $cache) -and
        ((Get-Content -LiteralPath $cache -Raw) -match '(?m)^ROCKETSWAP_PRIVATE_BUILD_ID:STRING=(.*)$')) { $buildId = $Matches[1].Trim() }
    $zip = [System.IO.Compression.ZipFile]::Open($staged, [System.IO.Compression.ZipArchiveMode]::Update)
    try {
        if ($zip.GetEntry('repair-release.json')) { throw 'A helper may not use the reserved name repair-release.json.' }
        $writer = [IO.StreamWriter]::new($zip.CreateEntry('repair-release.json').Open(), [Text.UTF8Encoding]::new($false))
        try { $writer.Write(([ordered]@{ schema = 1; version = $version; buildId = $buildId } | ConvertTo-Json -Compress)) }
        finally { $writer.Dispose() }
    } finally { $zip.Dispose() }
    Move-Item -LiteralPath $staged -Destination (Join-Path $root 'assets/repair/helpers.zip') -Force
    $vs = 'C:\Program Files\Microsoft Visual Studio\18\Community'
    & "$vs/Common7/Tools/Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    & "$vs/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" --build build/from-2.0-source --target RocketSwap
    if ($LASTEXITCODE) { throw 'App build failed' }
    # Asset-only changes need staging even if the native target is up to date.
    Copy-Item -Path assets/* -Destination build/from-2.0-source/bin/assets -Recurse -Force
    & "$PSScriptRoot/verify-runtime.ps1" -Assets "$root/build/from-2.0-source/bin/assets"
} finally { Pop-Location }
