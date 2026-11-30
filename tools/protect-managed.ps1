param(
    [Parameter(Mandatory = $true)][string]$StagingRoot
)

$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$stage = [System.IO.Path]::GetFullPath($StagingRoot)
$rootPrefix = [System.IO.Path]::GetFullPath($root).TrimEnd('\') + '\'
if (-not $stage.StartsWith($rootPrefix, [System.StringComparison]::OrdinalIgnoreCase)) {
    throw "The managed protection stage must be inside the RocketSwap workspace: $stage"
}
if (-not (Test-Path -LiteralPath $stage -PathType Container)) { throw "Staging folder not found: $stage" }

Push-Location $root
try {
    dotnet tool restore
    if ($LASTEXITCODE -ne 0) { throw "Could not restore the pinned Obfuscar tool." }

    $assemblies = @(Get-ChildItem -LiteralPath $stage -Recurse -File -Filter 'RocketSwap.*.dll' |
        Where-Object { $_.FullName -match '[\\/]assets[\\/]tools[\\/]' })
    foreach ($assembly in $assemblies) {
        # Reflection-based JSON contracts and native entry points are runtime
        # interfaces. Renaming private record constructor parameters breaks
        # System.Text.Json (notably RewardSession.Snapshot) in shipped builds.
        if ($assembly.Name -in @('RocketSwap.RankSpoofBridge.dll')) {
            Write-Host "Preserved runtime serialization contracts: $($assembly.Name)"
            continue
        }
        $work = Join-Path $stage ('.managed-protection\' + [Guid]::NewGuid().ToString('N'))
        $output = Join-Path $work 'output'
        New-Item -ItemType Directory -Path $output -Force | Out-Null
        $escapedAssembly = [Security.SecurityElement]::Escape($assembly.FullName)
        $escapedDirectory = [Security.SecurityElement]::Escape($assembly.DirectoryName)
        $escapedOutput = [Security.SecurityElement]::Escape($output)
        $config = Join-Path $work 'obfuscar.xml'
        $xml = @"
<?xml version="1.0" encoding="utf-8" ?>
<Obfuscator>
  <Var name="InPath" value="$escapedDirectory" />
  <Var name="OutPath" value="$escapedOutput" />
  <Var name="KeepPublicApi" value="true" />
  <Var name="HidePrivateApi" value="true" />
  <Var name="HideStrings" value="true" />
  <Var name="RenameProperties" value="false" />
  <Var name="ReuseNames" value="true" />
  <Var name="SkipGenerated" value="true" />
  <AssemblySearchPath path="$escapedDirectory" />
  <Module file="$escapedAssembly">
    <!-- JSON results use compiler-generated constructor names at runtime. -->
    <SkipType name="&lt;&gt;f__AnonymousType*" skipMethods="true" skipFields="true" skipProperties="true" />
  </Module>
</Obfuscator>
"@
        Set-Content -LiteralPath $config -Value $xml -Encoding UTF8
        dotnet tool run obfuscar.console -- $config
        if ($LASTEXITCODE -ne 0) { throw "Obfuscation failed for $($assembly.Name)" }
        $protected = Join-Path $output $assembly.Name
        if (-not (Test-Path -LiteralPath $protected -PathType Leaf)) {
            throw "Obfuscar did not produce $($assembly.Name)"
        }
        Copy-Item -LiteralPath $protected -Destination $assembly.FullName -Force
        Write-Host "Protected managed bridge: $($assembly.Name)"
    }
    if ($assemblies.Count -eq 0) { Write-Host "No first-party managed DLLs were present in the staging folder." }
}
finally {
    Pop-Location
    $temporary = Join-Path $stage '.managed-protection'
    if (Test-Path -LiteralPath $temporary) { Remove-Item -LiteralPath $temporary -Recurse -Force }
}
