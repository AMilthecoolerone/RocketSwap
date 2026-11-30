param(
    [Parameter(Mandatory = $true)][string]$AssetsRoot,
    # The release this archive belongs to. Full Repair refuses an archive whose
    # repair-release.json names another version or build. Defaults to the CMake
    # project version and a public build.
    [string]$Version = "",
    [string]$BuildId = "",
    [switch]$VerifyOnly
)
$ErrorActionPreference = 'Stop'
if (-not $Version) {
    $cmakeText = Get-Content -LiteralPath (Join-Path (Split-Path -Parent $PSScriptRoot) 'CMakeLists.txt') -Raw
    if ($cmakeText -notmatch '(?s)project\s*\(\s*RocketSwap\s+VERSION\s+(\d+\.\d+\.\d+)') {
        throw 'Could not read the RocketSwap version from CMakeLists.txt.'
    }
    $Version = $Matches[1]
}
if ($Version -notmatch '^\d+\.\d+\.\d+$') { throw "Invalid release version: $Version" }
if ($BuildId -and ($BuildId -notmatch '^\d+\.\d+\.\d+-[a-z0-9][a-z0-9.-]*$' -or
    -not $BuildId.StartsWith("$Version-", [StringComparison]::Ordinal))) {
    throw 'BuildId must start with the release version followed by a valid private suffix.'
}
# Must match kRepairReleaseEntry in src/backend/RepairArchive.h.
$releaseEntry = 'repair-release.json'
$releaseText = ([ordered]@{ schema = 1; version = $Version; buildId = $BuildId } | ConvertTo-Json -Compress)
Add-Type -AssemblyName System.IO.Compression
Add-Type -AssemblyName System.IO.Compression.FileSystem
$workspace = [IO.Path]::GetFullPath((Split-Path -Parent $PSScriptRoot)).TrimEnd('\','/') + [IO.Path]::DirectorySeparatorChar
$assets = [IO.Path]::GetFullPath($AssetsRoot)
if (-not $assets.StartsWith($workspace, [StringComparison]::OrdinalIgnoreCase)) {
    throw 'Repair packaging must use a staging folder inside this workspace.'
}
$toolsRoot = Join-Path $assets 'tools'
$archivePath = Join-Path $assets 'repair/helpers.zip'
if (-not (Test-Path -LiteralPath $toolsRoot -PathType Container)) { throw 'Staged tools folder is missing.' }
$forbidden = @('.pdb','.map','.ilk','.iobj','.ipdb','.cpp','.c','.h','.hpp','.rc','.cs','.py','.ps1')
$files = @(Get-ChildItem -LiteralPath $toolsRoot -Recurse -File)
if ($files.Count -eq 0) { throw 'Cannot package an empty helpers folder.' }
$expected = [Collections.Generic.Dictionary[string,string]]::new([StringComparer]::OrdinalIgnoreCase)

function Get-PortableRelativePath([string]$BasePath, [string]$FullPath) {
    $base = [IO.Path]::GetFullPath($BasePath).TrimEnd('\','/') + [IO.Path]::DirectorySeparatorChar
    $path = [IO.Path]::GetFullPath($FullPath)
    if (-not $path.StartsWith($base, [StringComparison]::OrdinalIgnoreCase)) {
        throw "Repair helper is outside the staged tools folder: $FullPath"
    }
    return $path.Substring($base.Length).Replace('\','/')
}

foreach ($file in $files) {
    if ($file.Attributes -band [IO.FileAttributes]::ReparsePoint) { throw 'Linked helper files are not allowed.' }
    $name = Get-PortableRelativePath $toolsRoot $file.FullName
    $extension = $file.Extension.ToLowerInvariant()
    $allowedRuntimePython = $extension -eq '.py' -and
        $name.StartsWith('custom-textures/runtime/', [StringComparison]::OrdinalIgnoreCase)
    if ($forbidden -contains $extension -and -not $allowedRuntimePython) {
        throw "Repair audit rejected source/debug artifact: $name"
    }
    if ($name -eq $releaseEntry) { throw "A helper may not use the reserved name $releaseEntry." }
    $expected.Add($name, $file.FullName)
}

function Test-RepairArchive([string]$Path) {
    $zip = [IO.Compression.ZipFile]::OpenRead($Path)
    try {
        $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
        $release = @($zip.Entries | Where-Object { $_.FullName -eq $releaseEntry })
        if ($release.Count -ne 1) { throw "Repair archive must contain exactly one $releaseEntry." }
        $reader = [IO.StreamReader]::new($release[0].Open())
        try { $recorded = $reader.ReadToEnd() | ConvertFrom-Json } finally { $reader.Dispose() }
        if ($recorded.schema -ne 1 -or $recorded.version -cne $Version -or $recorded.buildId -cne $BuildId) {
            throw "Repair archive release does not match: archive $($recorded.version)/$($recorded.buildId), expected $Version/$BuildId"
        }
        foreach ($entry in $zip.Entries) {
            $name = $entry.FullName
            if ($name -eq $releaseEntry) { continue }
            if (-not $expected.ContainsKey($name) -or -not $seen.Add($name)) {
                throw "Repair archive contains an unexpected or duplicate entry: $name"
            }
            $stream = $entry.Open()
            $sha = [Security.Cryptography.SHA256]::Create()
            try { $hash = [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','') }
            finally { $stream.Dispose(); $sha.Dispose() }
            $fileHash = (Get-FileHash -LiteralPath $expected[$name] -Algorithm SHA256).Hash
            if ($hash -ne $fileHash) { throw "Repair archive differs from staged runtime: $name" }
        }
        if ($seen.Count -ne $expected.Count) { throw 'Repair archive is missing staged runtime files.' }
    } finally { $zip.Dispose() }
}

if ($VerifyOnly) {
    Test-RepairArchive $archivePath
} else {
    $repairFolder = Split-Path -Parent $archivePath
    New-Item -ItemType Directory -Path $repairFolder -Force | Out-Null
    $temporary = Join-Path $repairFolder ('helpers-' + [guid]::NewGuid().ToString('N') + '.tmp')
    try {
        $zip = [IO.Compression.ZipFile]::Open($temporary, [IO.Compression.ZipArchiveMode]::Create)
        try {
            foreach ($name in ($expected.Keys | Sort-Object)) {
                [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($zip, $expected[$name], $name,
                    [IO.Compression.CompressionLevel]::Optimal) | Out-Null
            }
            $writer = [IO.StreamWriter]::new($zip.CreateEntry($releaseEntry).Open(), [Text.UTF8Encoding]::new($false))
            try { $writer.Write($releaseText) } finally { $writer.Dispose() }
        } finally { $zip.Dispose() }
        Test-RepairArchive $temporary
        if (Test-Path -LiteralPath $archivePath) { [IO.File]::Replace($temporary, $archivePath, [System.Management.Automation.Language.NullString]::Value) }
        else { [IO.File]::Move($temporary, $archivePath) }
    } finally {
        if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary -Force }
    }
}
Write-Host "Repair archive verified for $Version$(if ($BuildId) { " ($BuildId)" }): $($expected.Count) files match the staged runtime exactly."
