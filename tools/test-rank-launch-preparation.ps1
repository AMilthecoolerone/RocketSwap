$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$testCooked = "$root\build\rank-launch-test\CookedPCConsole"
$source = "C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole\GFX_PlayMenuV4_SF.upk"
$startup = "C:\Program Files\Epic Games\rocketleague\TAGame\CookedPCConsole\Startup.upk"
$ready = "$env:LOCALAPPDATA\RocketSwapRS\RankSpoofing\ready"
$bridge = "$root\build\release\bin\assets\tools\rank\RocketSwap.RankSpoofBridge.exe"

New-Item -ItemType Directory -Path $testCooked -Force | Out-Null
Copy-Item -LiteralPath $source -Destination "$testCooked\GFX_PlayMenuV4_SF.upk" -Force
Copy-Item -LiteralPath $startup -Destination "$testCooked\Startup.upk" -Force
Remove-Item -LiteralPath $ready -Force -ErrorAction SilentlyContinue

$process = Start-Process -FilePath $bridge -ArgumentList @(
    "run", $testCooked, "11", "22", "2000"
) -WindowStyle Hidden -PassThru

$deadline = [DateTime]::UtcNow.AddSeconds(30)
while (-not (Test-Path -LiteralPath $ready) -and -not $process.HasExited -and
       [DateTime]::UtcNow -lt $deadline) {
    Start-Sleep -Milliseconds 100
    $process.Refresh()
}

if (-not (Test-Path -LiteralPath $ready)) {
    if (-not $process.HasExited) { Stop-Process -Id $process.Id -Force }
    throw "Rank helper did not become ready within 30 seconds"
}

Stop-Process -Id $process.Id -Force -ErrorAction SilentlyContinue
Remove-Item -LiteralPath $ready -Force -ErrorAction SilentlyContinue
Write-Output "Rank helper reached ready state without deadlocking."
