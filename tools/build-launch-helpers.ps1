$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot

function Run-DotNet([string[]] $arguments) {
    & dotnet @arguments
    if ($LASTEXITCODE -ne 0) { throw "dotnet failed: $($arguments -join ' ')" }
}

Run-DotNet @("publish", "$root\tools\RankSpoofBridge\RankSpoofBridge.csproj", "-c", "Release", "-r", "win-x64", "--self-contained", "true")
Copy-Item -Path "$root\tools\RankSpoofBridge\bin\Release\net10.0-windows\win-x64\publish\*" -Destination "$root\assets\tools\rank" -Recurse -Force

Run-DotNet @("publish", "$root\tools\NameSpoofBridge\NameSpoofBridge.csproj", "-c", "Release", "-r", "win-x64", "--self-contained", "true")
Copy-Item -Path "$root\tools\NameSpoofBridge\bin\Release\net10.0-windows\win-x64\publish\*" -Destination "$root\assets\tools\name-spoof" -Recurse -Force

Run-DotNet @("publish", "$root\tools\TitleProxyHost\TitleProxyHost.csproj", "-c", "Release", "-r", "win-x64", "--self-contained", "true")
Copy-Item -Path "$root\tools\TitleProxyHost\bin\Release\net10.0-windows\win-x64\publish\*" -Destination "$root\assets\tools\title-proxy" -Recurse -Force
