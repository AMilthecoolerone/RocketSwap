param([Parameter(Mandatory=$true)][string]$Helper)
$ErrorActionPreference='Stop'
if (Get-Process RocketLeague -ErrorAction SilentlyContinue) { throw 'Close Rocket League before this check.' }
$root = Split-Path -Parent $PSScriptRoot
$fixture = Join-Path $root 'build\menu-ticker-session-fixture\game\TAGame\CookedPCConsole'
New-Item -ItemType Directory -Path $fixture -Force | Out-Null
$live = Join-Path $fixture 'GFxShell_SF.upk'
$backup = Join-Path ([Environment]::GetFolderPath('LocalApplicationData')) 'RocketSwapRS\MenuTicker\Backups\GFxShell_SF.7586ff85.orig.upk'
$originalHash = '7586ff859040eb3e9008351a825bc72381fd07f8a79cc68370c59b68c7684118'
$tickerHash = '298886c1ad79cfcf3d8abf4c78a80dae419dffd15c1aa76c7a0b82f7b8990bb9'
function Hash($path) { (Get-FileHash -LiteralPath $path -Algorithm SHA256).Hash.ToLowerInvariant() }
if ((Hash $backup) -ne $originalHash) { throw 'Fixture requires the verified original backup.' }
Copy-Item -LiteralPath (Join-Path $root 'assets\tools\menu-ticker\GFxShell_SF.upk') -Destination $live -Force
if ((Hash $live) -ne $tickerHash) { throw 'Fixture ticker does not match the known package.' }
$eventName = 'Local\RocketSwapRS.TickerSessionFixture.' + [Guid]::NewGuid().ToString('N')
$ready = [Threading.EventWaitHandle]::new($false,[Threading.EventResetMode]::ManualReset,$eventName)
$rank = [Threading.Mutex]::new($false,'Local\RocketSwapRS.Rank.Owner')
$held = $false
try {
    $held = $rank.WaitOne(0)
    if (-not $held) { throw 'Another rank operation is active; fixture aborted.' }
    $start = [Diagnostics.ProcessStartInfo]::new([IO.Path]::GetFullPath($Helper))
    $start.UseShellExecute=$false; $start.CreateNoWindow=$true
    foreach ($arg in @('watch-menu','2147483646',$fixture,$eventName)) { $start.ArgumentList.Add($arg) }
    $child = [Diagnostics.Process]::Start($start)
    if (-not $ready.WaitOne(5000)) { throw 'Watcher readiness failed.' }
    if ($child.WaitForExit(300) -or (Hash $live) -ne $tickerHash) { throw 'Watcher did not wait for rank rollback.' }
    $rank.ReleaseMutex(); $held=$false
    if (-not $child.WaitForExit(15000) -or $child.ExitCode -ne 0) { throw 'Watcher cleanup failed.' }
    if ((Hash $live) -ne $originalHash -or (Hash $backup) -ne $originalHash) { throw 'Exact original restore/backup retention failed.' }
    $response = & $Helper restore-menu $fixture | ConvertFrom-Json
    if (-not $response.success -or (Hash $live) -ne $originalHash) { throw 'Repeated restore failed.' }
    [IO.File]::WriteAllBytes($live,[byte[]](11,22,33,44))
    $updatedHash=Hash $live
    $response = & $Helper restore-menu $fixture | ConvertFrom-Json
    if (-not $response.success -or (Hash $live) -ne $updatedHash) { throw 'A different game menu was overwritten.' }
    Write-Output 'PASS: protected watcher readiness, parent-exit cleanup, rank rollback coordination, exact original restoration, idempotency, changed menu preserved.'
} finally {
    if ($held) { $rank.ReleaseMutex() }
    $rank.Dispose(); $ready.Dispose()
}
