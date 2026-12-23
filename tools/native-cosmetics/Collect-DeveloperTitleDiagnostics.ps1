param(
    [string]$PreviewRoot = $PSScriptRoot,
    [string]$ProfileRoot = (Join-Path $env:LOCALAPPDATA 'RocketSwapRS'),
    [string]$OutputPath = (Join-Path $PSScriptRoot 'DeveloperTitle-diagnostics.json')
)
$ErrorActionPreference = 'Stop'
# Read-only investigation. The only write is the requested diagnostic JSON.
# Never copy credentials, user/account IDs, full game logs or memory dumps.
function Read-SmallJson([string]$Path, [int]$MaxBytes = 16384) {
    try {
        $item = Get-Item -LiteralPath $Path -ErrorAction Stop
        if ($item.Length -gt $MaxBytes) { return $null }
        return (Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json)
    } catch { return $null }
}
function File-Hash([string]$Path) {
    if (Test-Path -LiteralPath $Path -PathType Leaf) {
        $stream = [IO.File]::OpenRead([IO.Path]::GetFullPath($Path))
        $sha = [Security.Cryptography.SHA256]::Create()
        try { return [BitConverter]::ToString($sha.ComputeHash($stream)).Replace('-','').ToLowerInvariant() }
        finally { $stream.Dispose(); $sha.Dispose() }
    }
    return $null
}
$now = [DateTimeOffset]::UtcNow.ToUnixTimeMilliseconds()
$titles = Join-Path $ProfileRoot 'DeveloperTitles'
$bridge = Read-SmallJson (Join-Path $titles 'bridge-status.json')
$connected = Read-SmallJson (Join-Path $titles 'connected-game.json')
$roster = Read-SmallJson (Join-Path $titles 'roster.json') 131072
$service = Read-SmallJson (Join-Path $titles 'service-status.json')
$journal = Read-SmallJson (Join-Path $ProfileRoot 'NativeInventory/session.json')
$avatar = Read-SmallJson (Join-Path $ProfileRoot 'NativeAvatar/session.json')
$crash = Read-SmallJson (Join-Path $ProfileRoot 'last-crash-details.json')
$access = Read-SmallJson (Join-Path $ProfileRoot 'build-access-status.json')
$entries = @(); if ($roster) { $entries = @($roster.roster) }
$liveEntries = @($entries | Where-Object { $_.expiresAtMs -gt $now })
$matching = $false
if ($connected) { $matching = @($liveEntries | Where-Object { $_.primaryId -ceq $connected.primaryId }).Count -gt 0 }
$enabled = $false
Get-ChildItem -LiteralPath $titles -Filter '*.json' -File -ErrorAction SilentlyContinue | ForEach-Object {
    if ($_.BaseName -match '^\d{1,24}$') {
        $preference = Read-SmallJson $_.FullName
        if ($preference.enabled -eq $true) { $enabled = $true }
    }
}
$game = @(Get-Process -Name RocketLeague -ErrorAction SilentlyContinue)
$client = @(Get-Process -Name RocketSwap -ErrorAction SilentlyContinue)
$runningClientHash = $null
$runningClientFolderMatches = $null
if ($client.Count -eq 1) {
    try {
        $activeClientPath = $client[0].Path
        if ($activeClientPath) {
            $runningClientHash = File-Hash $activeClientPath
            $runningClientFolderMatches = [IO.Path]::GetFullPath($activeClientPath).Equals(
                [IO.Path]::GetFullPath((Join-Path $PreviewRoot 'RocketSwap.exe')),[StringComparison]::OrdinalIgnoreCase)
        }
    } catch {}
}
$stages = @()
$logCandidates = @()
foreach ($documents in @([Environment]::GetFolderPath('MyDocuments'),(Join-Path $env:USERPROFILE 'Documents')) | Select-Object -Unique) {
    if ($documents) {
        $candidate = Join-Path $documents 'My Games/Rocket League/TAGame/Logs/Launch.log'
        if (Test-Path -LiteralPath $candidate) { $logCandidates += Get-Item -LiteralPath $candidate }
    }
}
$gameLog = $logCandidates | Sort-Object LastWriteTime -Descending | Select-Object -First 1
$rootMatchesLog = $null
$logReadLimitReached = $false
if ($gameLog) {
    # Include startup stages even after a long match. Keep only whitelisted
    # records, never full log lines or the base-directory path.
    $stream = [IO.File]::Open($gameLog.FullName,[IO.FileMode]::Open,[IO.FileAccess]::Read,[IO.FileShare]::ReadWrite)
    $reader = [IO.StreamReader]::new($stream)
    try {
        $lines = 0
        while (($line = $reader.ReadLine()) -ne $null -and $lines -lt 200000) {
            $lines++
            if ($line -match '^\[([0-9.]+)\] RocketSwapDeveloper: \[GFx\] (ui-start|native-bridge-ready|native-request-timeout|scoreboard-hook-active|scoreboard-id-supported|scoreboard-id-unsupported|scoreboard-developer-match|roster-count-[0-9]+)\s*$') {
                $stages += [ordered]@{gameSeconds=[double]$Matches[1];stage=$Matches[2]}
            } elseif ($avatar.cooked -and $line -match '(?:^|\])\s*Log:\s*Base directory:\s*(.+)$') {
                try {
                    $liveRoot = [IO.Path]::GetFullPath((Join-Path $Matches[1].Trim() '../..')).TrimEnd('\','/')
                    $preparedRoot = [IO.Path]::GetFullPath((Join-Path $avatar.cooked '../..')).TrimEnd('\','/')
                    $rootMatchesLog = $liveRoot.Equals($preparedRoot,[StringComparison]::OrdinalIgnoreCase)
                } catch {}
            }
        }
        $logReadLimitReached = $lines -ge 200000
    } finally { $reader.Dispose() }
}
$uiPackages = @()
if ($avatar.cooked) {
    foreach ($entry in $avatar.files.PSObject.Properties) {
        if ($entry.Name -notin @('Startup.upk','GFxShell_SF.upk','GFX_StartMenu_SF.upk','GFX_PlayMenuV4_SF.upk')) { continue }
        $hash = $null
        try { $hash = File-Hash (Join-Path $avatar.cooked $entry.Name) } catch {}
        $uiPackages += [ordered]@{name=$entry.Name;matchesPreparedHash=$(if($hash){$hash -ceq $entry.Value.applied}else{$null})}
    }
}
$crashSummary = $null
if ($crash) {
    $crashSummary = [ordered]@{}
    if ($crash.recordedAtUtc -match '^\d{4}-\d{2}-\d{2}T\d{2}:\d{2}:\d{2}Z$') { $crashSummary.recordedAtUtc=$crash.recordedAtUtc }
    if ($crash.exceptionCode -match '^0x[0-9A-Fa-f]{8}$') { $crashSummary.exceptionCode=$crash.exceptionCode }
    if ($crash.module -match '^[A-Za-z0-9_.-]{1,128}$') { $crashSummary.module=$crash.module }
    if ($crash.moduleOffset -match '^0x[0-9A-Fa-f]{1,16}$') { $crashSummary.moduleOffset=$crash.moduleOffset }
    if ($crash.build -match '^[A-Za-z0-9 :]{1,64}$') { $crashSummary.build=$crash.build }
}
$serviceSummary = $null
if ($service) {
    $serviceSummary = [ordered]@{ageSeconds=[math]::Round(($now-$service.observedAtMs)/1000,1);serverSuccess=[bool]$service.serverSuccess}
    foreach ($name in @('running','canPublish','enabled','active','hasConnectedGame','connectedGameInRoster')) {
        if ($service.PSObject.Properties.Name -contains $name) { $serviceSummary[$name]=[bool]$service.$name }
    }
    if ($service.rosterCount -is [ValueType]) { $serviceSummary.rosterCount=$service.rosterCount }
    if ($service.failurePhase -in @('connected-game','register','sync','response')) { $serviceSummary.failurePhase=$service.failurePhase }
}
$report = [ordered]@{
    format=1
    capturedAtUtc=[DateTime]::UtcNow.ToString('yyyy-MM-ddTHH:mm:ssZ')
    clientRunning=($client.Count -gt 0)
    gameRunning=($game.Count -gt 0)
    stagedClientSha256=(File-Hash (Join-Path $PreviewRoot 'RocketSwap.exe'))
    runningClientSha256=$runningClientHash
    runningClientFolderMatchesPreview=$runningClientFolderMatches
    nativeHelperSha256=(File-Hash (Join-Path $PreviewRoot 'assets/tools/native-avatar/runtime/RocketSwap.NativeAvatar/RocketSwap.NativeAvatar.exe'))
    developerModuleSha256=(File-Hash (Join-Path $PreviewRoot 'assets/tools/native-avatar/runtime/RocketSwap.NativeAvatar/_internal/DeveloperTitle.abc'))
    developerPreferenceEnabled=$enabled
    nativeInventoryProtocol=$(if($journal){$journal.developerBridge}else{$null})
    avatarPackageCount=$(if($avatar){@($avatar.files.PSObject.Properties).Count}else{0})
    avatarPackages=$uiPackages
    preparedGameRootMatchesLog=$rootMatchesLog
    listenerStatusPresent=($null -ne $bridge)
    gameOwnedPolls=$(if($bridge){$bridge.gameOwnedPolls}else{0})
    observedBridgeRequests=$(if($bridge){$bridge.observedRequests}else{$null})
    rejectedBridgePeerRequests=$(if($bridge){$bridge.rejectedPeerRequests}else{$null})
    servedRosterCount=$(if($bridge){$bridge.servedRosterCount}else{$null})
    lastGamePollAgeSeconds=$(if($bridge -and $bridge.lastPollAtMs){[math]::Round(($now-$bridge.lastPollAtMs)/1000,1)}else{$null})
    hasConnectedEpicAccount=$(if($bridge){[bool]$bridge.hasConnectedEpicAccount}else{$false})
    connectedGameAgeSeconds=$(if($connected){[math]::Round(($now-$connected.observedAtMs)/1000,1)}else{$null})
    rosterFilePresent=($null -ne $roster)
    rosterAgeSeconds=$(if($roster){[math]::Round(($now-$roster.fetchedAtMs)/1000,1)}else{$null})
    rosterCount=$entries.Count
    unexpiredRosterCount=$liveEntries.Count
    connectedGameInRoster=$matching
    service=$serviceSummary
    gameLogAvailable=($null -ne $gameLog)
    gameLogReadLimitReached=$logReadLimitReached
    gameStages=@($stages | Select-Object -Last 30)
    previousSessionFailedMarkerPresent=(Test-Path -LiteralPath (Join-Path $ProfileRoot 'previous-session.failed'))
    lastCrash=$crashSummary
    lastBuildAccessCheck=$(if($access){[ordered]@{ageSeconds=[math]::Round(($now-$access.observedAtMs)/1000,1);allowed=[bool]$access.allowed;closingAfterNotice=[bool]$access.closingAfterNotice}}else{$null})
}
$json = $report | ConvertTo-Json -Depth 6
[IO.File]::WriteAllText([IO.Path]::GetFullPath($OutputPath),$json,[Text.UTF8Encoding]::new($false))
Write-Output $json
Write-Host 'Saved DeveloperTitle-diagnostics.json. It contains status, build hashes and whitelisted stages, without account IDs or credentials.'
