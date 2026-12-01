param(
    [ValidatePattern('^\d+\.\d+\.\d+$')][string]$Version = "2.6.7",
    [string]$PrivateBuildId = "",
    [ValidatePattern('^[A-Za-z0-9][A-Za-z0-9.-]*$')][string]$OutputSuffix = "",
    [switch]$SkipManagedProtection,
    [string]$CertificatePath = "",
    [string]$CertificatePassword = ""
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
if ($PrivateBuildId -and ($PrivateBuildId -notmatch '^\d+\.\d+\.\d+-[a-z0-9][a-z0-9.-]*$' -or
    -not $PrivateBuildId.StartsWith("$Version-", [StringComparison]::Ordinal))) {
    throw 'PrivateBuildId must start with the release version followed by a valid private suffix.'
}
$displayVersion = $Version
if ($PrivateBuildId) {
    $displayVersion = $PrivateBuildId
    $privateSuffix = $PrivateBuildId.Substring($Version.Length + 1)
    if ($OutputSuffix -and $OutputSuffix -ne $privateSuffix) {
        throw 'OutputSuffix must match the compiled PrivateBuildId suffix.'
    }
    $OutputSuffix = $privateSuffix
} elseif ($OutputSuffix -match '^qa(?:[.-]|$)') {
    throw 'QA output requires an explicit PrivateBuildId; a folder suffix does not select the build channel.'
}
$buildName = if ($PrivateBuildId) { "production-$PrivateBuildId" } else { 'production-public' }
$build = Join-Path $root "build\$buildName"
$release = Join-Path $root "release\$Version"
$stage = Join-Path $release ".portable-payload-$displayVersion"
$portableName = "RocketSwap-$Version"
if ($OutputSuffix) { $portableName += "-$OutputSuffix" }
$portable = Join-Path $release $portableName

# Support both the current Visual Studio release and VS 2022. Ninja gives the
# pipeline one predictable single-configuration layout on either installation.
$visualStudioRoots = @(
    'C:\Program Files\Microsoft Visual Studio\18\Community',
    'C:\Program Files\Microsoft Visual Studio\2022\Community'
)
$visualStudioRoot = $visualStudioRoots | Where-Object {
    Test-Path -LiteralPath (Join-Path $_ 'Common7\Tools\Launch-VsDevShell.ps1')
} | Select-Object -First 1
if ([string]::IsNullOrWhiteSpace($visualStudioRoot)) {
    throw 'Visual Studio with Desktop development for C++ was not found.'
}
$cmake = Join-Path $visualStudioRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja = Join-Path $visualStudioRoot 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$vsDevShell = Join-Path $visualStudioRoot 'Common7\Tools\Launch-VsDevShell.ps1'

$cmakeText = Get-Content -LiteralPath (Join-Path $root 'CMakeLists.txt') -Raw
if ($cmakeText -notmatch '(?s)project\s*\(\s*RocketSwap\s+VERSION\s+(\d+\.\d+\.\d+)') {
    throw 'Could not read the RocketSwap version from CMakeLists.txt.'
}
if ($Matches[1] -ne $Version) {
    throw "Release version $Version does not match CMake project version $($Matches[1]). Update CMakeLists.txt first."
}

foreach ($required in @($cmake, $ninja, $vsDevShell)) {
    if (-not (Test-Path -LiteralPath $required)) { throw "Required build tool is missing: $required" }
}

# Exact known workspace targets only. This never removes user data or an install.
foreach ($target in @($build, $stage, $portable)) {
    $full = [System.IO.Path]::GetFullPath($target)
    $prefix = [System.IO.Path]::GetFullPath($root).TrimEnd('\') + '\'
    if (-not $full.StartsWith($prefix, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to clean a path outside the workspace: $full"
    }
    if (Test-Path -LiteralPath $full) { Remove-Item -LiteralPath $full -Recurse -Force }
}
New-Item -ItemType Directory -Path $build, $stage, $release -Force | Out-Null

# Do not leave an older setup wizard beside the new portable release where it
# can be mistaken for the supported download.
foreach ($legacyOutput in @(
    (Join-Path $release "RocketSwap-Setup-$Version.exe"),
    (Join-Path $release 'manifest.json')
)) {
    if (Test-Path -LiteralPath $legacyOutput) {
        Remove-Item -LiteralPath $legacyOutput -Force
    }
}

& $vsDevShell -Arch amd64 -HostArch amd64 -SkipAutomaticLocation
if (-not $?) { throw 'Visual Studio developer environment setup failed.' }

# Package freshly built feature helpers, never a stale private-build copy.
& (Join-Path $PSScriptRoot 'build-feature-runtime.ps1')
if (-not $?) { throw 'Feature runtime build failed.' }

# -U drops values cached by an earlier configure, so the version and the public
# release, changelog and issue links always come from CMakeLists.txt.
& $cmake -S $root -B $build -G Ninja -DCMAKE_BUILD_TYPE=Release `
    -U ROCKETSWAP_BUILD_VERSION -U ROCKETSWAP_RELEASES_REPO -U ROCKETSWAP_CHANGELOG_URL -U ROCKETSWAP_ISSUES_URL `
    "-DCMAKE_MAKE_PROGRAM=$ninja" "-DROCKETSWAP_PRIVATE_BUILD_ID:STRING=$PrivateBuildId"
if ($LASTEXITCODE -ne 0) { throw 'CMake configuration failed.' }
& $cmake --build $build --target RocketSwap RocketSwapUpdateBootstrap RocketSwapLegacyLauncher RocketSwapOverlayContracts RocketSwapLaunchContracts RocketSwapUpdateBootstrapContracts RocketSwapUpdateSignatureContracts RocketSwapPublicErrorContracts
if ($LASTEXITCODE -ne 0) { throw 'Native hardened Release build failed.' }
& (Join-Path $build 'bin/RocketSwapPublicErrorContracts.exe')
if ($LASTEXITCODE -ne 0) { throw 'Public error message contracts failed.' }
& (Join-Path $build 'bin/RocketSwapOverlayContracts.exe') (Join-Path $build 'overlay-contract-fixture')
if ($LASTEXITCODE -ne 0) { throw 'Scoreboard rank/update contracts failed.' }
& (Join-Path $build 'bin/RocketSwapLaunchContracts.exe')
if ($LASTEXITCODE -ne 0) { throw 'Inventory launch/failure rollback contracts failed.' }
& (Join-Path $build 'bin/RocketSwapUpdateBootstrapContracts.exe') (Join-Path $build 'update-bootstrap-fixture')
if ($LASTEXITCODE -ne 0) { throw 'Update bootstrap lock contracts failed.' }
& (Join-Path $build 'bin/RocketSwapUpdateSignatureContracts.exe') (Join-Path $build 'update-signature-fixture')
if ($LASTEXITCODE -ne 0) { throw 'Update signature contracts failed.' }
& $cmake --install $build --config Release --prefix $stage
if ($LASTEXITCODE -ne 0) { throw 'Release staging failed.' }

if (-not $SkipManagedProtection) {
    & (Join-Path $PSScriptRoot 'protect-managed.ps1') -StagingRoot $stage
    if (-not $?) { throw 'Managed bridge protection failed.' }
}

& (Join-Path $PSScriptRoot 'verify-runtime.ps1') -Assets (Join-Path $stage 'bin/assets')
python (Join-Path $PSScriptRoot 'verify-scoreboard-assets.py') (Join-Path $stage 'bin/assets')
if ($LASTEXITCODE -ne 0) { throw 'Packaged scoreboard assets failed verification.' }
python (Join-Path $PSScriptRoot 'verify-menu-ticker.py') (Join-Path $stage 'bin/assets')
if ($LASTEXITCODE -ne 0) { throw 'Packaged Discord menu banner verification failed.' }
dotnet run --project (Join-Path $PSScriptRoot 'release-contract-tests/Tests.csproj') -c Release -- (Join-Path $stage 'bin/assets/tools/rank/RocketSwap.RankSpoofBridge.dll')
if ($LASTEXITCODE -ne 0) { throw 'Packaged season reward contract failed.' }
dotnet run --project (Join-Path $PSScriptRoot 'spawn-release-contract-tests/Tests.csproj') -c Release -- `
    (Join-Path $stage 'bin/assets/tools/title-proxy/RocketSwap.TitleProxyHost.dll') (Join-Path $build 'packaged-spawn-contract-fixture')
if ($LASTEXITCODE -ne 0) { throw 'Packaged inventory restore/replay contracts failed.' }

# Rocket League package keys are not shipped. RocketSwap downloads them, signed,
# from data.rocketswap.dev (src/update/GameKeys.cpp); the checks above were the
# last step that needed them. Remove them before the repair archive is built so
# Repair and the install check never expect them either.
$stagedTools = Join-Path $stage 'bin/assets/tools'
foreach ($keyFile in @('custom-textures/keys.txt', 'rank/backend/keys.txt', 'swapper/keys.txt',
                       'swapper/Resources/keys.txt', 'rocketswap-textures/assets/upk_keys.txt',
                       'rocketswap-textures/win-x64/assets/upk_keys.txt')) {
    Remove-Item -LiteralPath (Join-Path $stagedTools $keyFile) -Force -ErrorAction SilentlyContinue
}
$shippedKeys = @(Get-ChildItem -LiteralPath $stage -Recurse -File |
    Where-Object { @('keys.txt', 'upk_keys.txt') -contains $_.Name.ToLowerInvariant() })
if ($shippedKeys.Count -gt 0) {
    throw "Release audit found game key files that must not ship:`n" +
        (($shippedKeys | ForEach-Object { $_.FullName.Substring($stage.Length + 1) }) -join [Environment]::NewLine)
}

$forbiddenExtensions = @('.pdb', '.map', '.ilk', '.iobj', '.ipdb', '.cpp', '.c', '.h', '.hpp', '.rc', '.cs', '.py', '.ps1')
$leaks = @(Get-ChildItem -LiteralPath $stage -Recurse -File | Where-Object {
    $extension = $_.Extension.ToLowerInvariant()
    if ($forbiddenExtensions -notcontains $extension) { return $false }

    # The frozen custom-texture helper intentionally ships Python modules as
    # runtime dependencies. Keep rejecting Python source everywhere else.
    $relativePath = $_.FullName.Substring($stage.Length + 1).Replace('\', '/')
    if ($extension -eq '.py' -and
        $relativePath.StartsWith('bin/assets/tools/custom-textures/runtime/', [StringComparison]::OrdinalIgnoreCase)) {
        return $false
    }

    return $true
})
if ($leaks.Count -gt 0) {
    $names = ($leaks | ForEach-Object { $_.FullName.Substring($stage.Length + 1) }) -join [Environment]::NewLine
    throw "Release audit rejected source/debug artifacts:`n$names"
}

# Rebuild the development repair ZIP from the protected staging files only.
# The archive records this release and build; full Repair refuses any other.
& (Join-Path $PSScriptRoot 'build-release-repair.ps1') -AssetsRoot (Join-Path $stage 'bin/assets') -Version $Version -BuildId $PrivateBuildId
& (Join-Path $PSScriptRoot 'build-release-repair.ps1') -AssetsRoot (Join-Path $stage 'bin/assets') -Version $Version -BuildId $PrivateBuildId -VerifyOnly

$stagedBin = Join-Path $stage 'bin'
$stagedExecutable = Join-Path $stagedBin 'RocketSwap.exe'
if (-not (Test-Path -LiteralPath $stagedExecutable)) {
    throw 'The portable payload does not contain RocketSwap.exe.'
}
$legacyLauncher = Join-Path $stagedBin 'Rocket Swap.exe'
if (-not (Test-Path -LiteralPath $legacyLauncher)) {
    throw 'The portable payload does not contain the Rocket Swap.exe compatibility launcher.'
}

# Everything installed by CMake lives below bin. Promote that directory as the
# portable release so RocketSwap.exe sits beside assets/ and can be launched
# directly without registry changes, shortcuts, an uninstaller, or a wizard.
Move-Item -LiteralPath $stagedBin -Destination $portable
Remove-Item -LiteralPath $stage -Force
$executable = Join-Path $portable 'RocketSwap.exe'

if (-not [string]::IsNullOrWhiteSpace($CertificatePath)) {
    $signtool = (Get-Command signtool.exe -ErrorAction Stop).Source
    & $signtool sign /fd SHA256 /td SHA256 /tr 'http://timestamp.digicert.com' `
        /f $CertificatePath /p $CertificatePassword $executable
    if ($LASTEXITCODE -ne 0) { throw 'RocketSwap.exe code signing failed.' }
}

$hash = (Get-FileHash -LiteralPath $executable -Algorithm SHA256).Hash.ToLowerInvariant()
$file = Get-Item -LiteralPath $executable
$manifest = [ordered]@{
    version = $displayVersion
    baseVersion = $Version
    channel = $(if ($PrivateBuildId) { 'private' } else { 'public' })
    releaseType = 'portable'
    folder = (Split-Path -Leaf $portable)
    executableFile = $file.Name
    sha256 = $hash
    size = $file.Length
    notes = "RocketSwap $displayVersion"
}
$manifest | ConvertTo-Json | Set-Content -LiteralPath `
    (Join-Path $release "portable-manifest-$displayVersion.json") -Encoding UTF8
# The compatibility manifest always describes the public portable release.
if (-not $PrivateBuildId) {
$manifest | ConvertTo-Json | Set-Content -LiteralPath `
    (Join-Path $release 'portable-manifest.json') -Encoding UTF8
}

Write-Host ""
Write-Host "Portable release ready: $portable"
Write-Host "Launch: $executable"
Write-Host "SHA-256: $hash"
