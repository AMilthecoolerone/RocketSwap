$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
Push-Location $root
try {
    $projects = @(
        @('TitleProxyHost','title-runtime','title-proxy'),
        @('NameSpoofBridge','name-runtime','name-spoof'),
        @('RankSpoofBridge','rank-runtime','rank')
    )
    foreach ($project in $projects) {
        dotnet publish "tools/$($project[0])/$($project[0]).csproj" -c Release -r win-x64 --self-contained true -o "build/from-2.0-source/$($project[1])"
        if ($LASTEXITCODE) { throw "Build failed: $($project[0])" }
        Get-ChildItem "build/from-2.0-source/$($project[1])" -Exclude *.pdb | Copy-Item -Destination "assets/tools/$($project[2])" -Recurse -Force
    }
    # Preserve old symbols outside the distributed application, rather than deleting them.
    $symbolBackup = Join-Path $root ('backups/public-symbols-' + [guid]::NewGuid().ToString('N'))
    foreach ($relative in @('assets','build/from-2.0-source/bin/assets')) {
        $base = Join-Path $root $relative
        if (!(Test-Path -LiteralPath $base)) { continue }
        foreach ($symbol in Get-ChildItem -LiteralPath $base -Filter *.pdb -Recurse -File) {
            $destination = Join-Path $symbolBackup ([IO.Path]::GetRelativePath($root,$symbol.FullName))
            New-Item -ItemType Directory -Path (Split-Path -Parent $destination) -Force | Out-Null
            Move-Item -LiteralPath $symbol.FullName -Destination $destination
        }
    }
    & "$PSScriptRoot/build-release-repair.ps1" -AssetsRoot (Join-Path $root 'assets')
    $vs = 'C:\Program Files\Microsoft Visual Studio\18\Community'
    & "$vs/Common7/Tools/Launch-VsDevShell.ps1" -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
    & "$vs/Common7/IDE/CommonExtensions/Microsoft/CMake/CMake/bin/cmake.exe" --build build/from-2.0-source --target RocketSwap
    if ($LASTEXITCODE) { throw 'App build failed' }
    Copy-Item -Path assets/* -Destination build/from-2.0-source/bin/assets -Recurse -Force
    & "$PSScriptRoot/verify-runtime.ps1" -Assets "$root/build/from-2.0-source/bin/assets"
} finally { Pop-Location }
