$ErrorActionPreference = "Stop"
$root = Split-Path -Parent $PSScriptRoot
$bridge = Join-Path $root 'build\release\bin\assets\tools\name-spoof\RocketSwap.NameSpoofBridge.exe'
$ready = "$env:LOCALAPPDATA\RocketSwapRS\NameSpoofing\ready"
$keyPath = "HKCU:\Software\Microsoft\Windows\CurrentVersion\Internet Settings"
$names = @("ProxyEnable", "ProxyServer", "ProxyOverride", "AutoConfigURL")

function Read-ProxyState {
    $key = Get-Item -LiteralPath $keyPath
    $state = [ordered]@{}
    foreach ($name in $names) {
        if ($key.GetValueNames() -contains $name) { $state[$name] = $key.GetValue($name) }
        else { $state[$name] = $null }
    }
    return $state
}

& $bridge cleanup
$before = Read-ProxyState
$process = $null
try {
    Remove-Item -LiteralPath $ready -Force -ErrorAction SilentlyContinue
    $process = Start-Process -FilePath $bridge -ArgumentList @(
        "run", "2e4b5a405d6a4cab800f1603f94d04a9", "."
    ) -WindowStyle Hidden -PassThru
    $deadline = [DateTime]::UtcNow.AddSeconds(20)
    while (-not (Test-Path -LiteralPath $ready) -and -not $process.HasExited -and
           [DateTime]::UtcNow -lt $deadline) {
        Start-Sleep -Milliseconds 100
        $process.Refresh()
    }
    if (-not (Test-Path -LiteralPath $ready)) { throw "Name proxy did not become ready" }
    Stop-Process -Id $process.Id -Force
    $process = $null
    & $bridge cleanup
    $after = Read-ProxyState
    if (($before | ConvertTo-Json -Compress) -ne ($after | ConvertTo-Json -Compress)) {
        throw "Windows proxy state was not restored exactly"
    }
    Write-Output "Name proxy crash cleanup restored Windows proxy state exactly."
}
finally {
    if ($process -and -not $process.HasExited) { Stop-Process -Id $process.Id -Force }
    & $bridge cleanup
}
