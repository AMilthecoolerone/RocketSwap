param(
    [string]$RocketLeagueLogDirectory = "$env:USERPROFILE\Documents\My Games\Rocket League\TAGame\Logs",
    [switch]$ValidateOnly
)

$ErrorActionPreference = 'Stop'

trap {
    $details = ($_ | Out-String).Trim()
    try { $details | Set-Content -LiteralPath (Join-Path $PSScriptRoot 'startup-error.log') -Encoding utf8 } catch {}
    if (-not $ValidateOnly) {
        try {
            Add-Type -AssemblyName System.Windows.Forms -ErrorAction SilentlyContinue
            [void][Windows.Forms.MessageBox]::Show(
                "The UDP diagnostic could not start.`r`n`r`n$details`r`n`r`nThe same details were saved to startup-error.log.",
                'RocketSwap UDP diagnostic startup error',
                [Windows.Forms.MessageBoxButtons]::OK,
                [Windows.Forms.MessageBoxIcon]::Error
            )
        } catch {}
    }
    exit 1
}

function Test-Administrator {
    $identity = [Security.Principal.WindowsIdentity]::GetCurrent()
    $principal = [Security.Principal.WindowsPrincipal]::new($identity)
    return $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

if (-not $ValidateOnly -and -not (Test-Administrator)) {
    $arguments = @(
        '-NoProfile',
        '-ExecutionPolicy', 'Bypass',
        '-File', ('"{0}"' -f $PSCommandPath),
        '-RocketLeagueLogDirectory', ('"{0}"' -f $RocketLeagueLogDirectory)
    ) -join ' '
    Start-Process -FilePath 'powershell.exe' -Verb RunAs -ArgumentList $arguments
    exit
}

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName System.Drawing

function Read-SharedText([string]$path) {
    $stream = [IO.File]::Open($path, 'Open', 'Read', 'ReadWrite')
    try {
        $reader = [IO.StreamReader]::new($stream, $true)
        try { return $reader.ReadToEnd() } finally { $reader.Dispose() }
    } finally {
        $stream.Dispose()
    }
}

$toolRoot = Split-Path -Parent $PSCommandPath
$workspaceRoot = Split-Path -Parent (Split-Path -Parent $toolRoot)
$captureRoot = Join-Path $workspaceRoot 'diagnostics\match-udp'
$sessionName = Get-Date -Format 'yyyyMMdd-HHmmss'
$sessionDirectory = Join-Path $captureRoot $sessionName
New-Item -ItemType Directory -Path $sessionDirectory -Force | Out-Null

$etlPath = Join-Path $sessionDirectory 'match.etl'
$pcapPath = Join-Path $sessionDirectory 'match.pcapng'
$textPath = Join-Path $sessionDirectory 'match.txt'
$eventsPath = Join-Path $sessionDirectory 'events.tsv'
$sessionPath = Join-Path $sessionDirectory 'session.json'
"event`tlocal_time`tutc_time`tnote" | Set-Content -LiteralPath $eventsPath -Encoding utf8

$script:captureStarted = $false
$script:captureStarting = $false
$script:captureStopped = $false
$script:gameEndpoint = $null
$script:activeLog = $null
$script:autoStopAt = $null
$script:startingGameUrlCounts = @{}

Get-ChildItem -LiteralPath $RocketLeagueLogDirectory -Filter 'Launch*.log' -File -ErrorAction SilentlyContinue |
    ForEach-Object {
        try {
            $text = Read-SharedText $_.FullName
            $script:startingGameUrlCounts[$_.FullName] = [regex]::Matches($text, 'GameURL="\d{1,3}(?:\.\d{1,3}){3}:\d+"').Count
        } catch {
            $script:startingGameUrlCounts[$_.FullName] = 0
        }
    }

if ($ValidateOnly) {
    "Validation succeeded. Rocket League logs indexed: $($script:startingGameUrlCounts.Count)"
    exit 0
}

function Add-Marker([string]$eventName, [string]$note = '') {
    $now = [DateTimeOffset]::Now
    $safeNote = ($note -replace "[`r`n`t]", ' ').Trim()
    "{0}`t{1}`t{2}`t{3}" -f $eventName, $now.ToString('o'), $now.UtcDateTime.ToString('o'), $safeNote |
        Add-Content -LiteralPath $eventsPath -Encoding utf8
}

function Invoke-PktMonQuiet([string[]]$arguments) {
    try {
        $process = Start-Process -FilePath "$env:SystemRoot\System32\PktMon.exe" -ArgumentList $arguments -WindowStyle Hidden -Wait -PassThru
        return $process.ExitCode
    } catch {
        return -1
    }
}

function Test-NoPktMonFilters([string]$listing) {
    if ([string]::IsNullOrWhiteSpace($listing)) { return $false }
    return ($listing -match '(?i)no filters') -or ($listing -match '(?im)^\s*none\s*$')
}

function Find-NewGameEndpoint {
    $logs = Get-ChildItem -LiteralPath $RocketLeagueLogDirectory -Filter 'Launch*.log' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending
    foreach ($log in $logs) {
        $text = Read-SharedText $log.FullName
        $matches = [regex]::Matches($text, 'GameURL="(?<ip>\d{1,3}(?:\.\d{1,3}){3}):(?<port>\d+)"')
        $startingCount = 0
        if ($script:startingGameUrlCounts.ContainsKey($log.FullName)) {
            $startingCount = [int]$script:startingGameUrlCounts[$log.FullName]
        }
        if ($matches.Count -gt $startingCount) {
            $match = $matches[$matches.Count - 1]
            return [pscustomobject]@{
                IP = $match.Groups['ip'].Value
                Port = [int]$match.Groups['port'].Value
                Log = $log.FullName
                ExistingMatch = $false
            }
        }
    }
    return $null
}

function Find-ActiveExistingGameEndpoint {
    $rocketLeague = Get-Process -Name 'RocketLeague' -ErrorAction SilentlyContinue | Select-Object -First 1
    if ($null -eq $rocketLeague) { return $null }
    $log = Get-ChildItem -LiteralPath $RocketLeagueLogDirectory -Filter 'Launch*.log' -File -ErrorAction SilentlyContinue |
        Sort-Object LastWriteTime -Descending | Select-Object -First 1
    if ($null -eq $log) { return $null }

    $text = Read-SharedText $log.FullName
    $matches = [regex]::Matches($text, 'GameURL="(?<ip>\d{1,3}(?:\.\d{1,3}){3}):(?<port>\d+)"')
    if ($matches.Count -eq 0) { return $null }
    $match = $matches[$matches.Count - 1]
    $ip = $match.Groups['ip'].Value
    $port = [int]$match.Groups['port'].Value
    $afterEndpoint = $text.Substring($match.Index)
    $mapLoads = [regex]::Matches($afterEndpoint, '(?im)Log:\s+LoadMap:\s*(?<target>[^\r\n]+)')
    if ($mapLoads.Count -eq 0) { return $null }
    $lastMap = $mapLoads[$mapLoads.Count - 1].Groups['target'].Value.Trim()
    if (-not $lastMap.StartsWith("${ip}:${port}/", [StringComparison]::OrdinalIgnoreCase)) {
        return $null
    }
    return [pscustomobject]@{
        IP = $ip
        Port = $port
        Log = $log.FullName
        ExistingMatch = $true
    }
}

function Start-BroadCapture {
    $existingFilters = (& pktmon filter list 2>&1 | Out-String).Trim()
    if (-not (Test-NoPktMonFilters $existingFilters)) {
        $existingFilters | Set-Content -LiteralPath (Join-Path $sessionDirectory 'pktmon-filters-before.txt') -Encoding utf8
        $choice = [Windows.Forms.MessageBox]::Show(
            'Windows Packet Monitor has filters from another tool. Clear all existing Packet Monitor filters and continue? The current listing will be saved in this diagnostic session.',
            'Existing Packet Monitor filters',
            [Windows.Forms.MessageBoxButtons]::YesNo,
            [Windows.Forms.MessageBoxIcon]::Warning
        )
        if ($choice -ne [Windows.Forms.DialogResult]::Yes) {
            throw 'Capture cancelled because existing Packet Monitor filters were preserved.'
        }
        [void](Invoke-PktMonQuiet @('filter', 'remove'))
        $existingFilters = (& pktmon filter list 2>&1 | Out-String).Trim()
        if (-not (Test-NoPktMonFilters $existingFilters)) {
            throw 'Packet Monitor filters could not be cleared.'
        }
    }
    try {
        # Start before GameURL appears so the initial UE3 handshake is not lost.
        # The final analyzer narrows this temporary UDP capture to the discovered
        # private-match endpoint.
        & pktmon filter add RocketSwapPreHandshake -t UDP | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Packet Monitor filter could not be added (exit code $LASTEXITCODE)." }
        & pktmon start --capture --comp nics --type flow --pkt-size 0 --file-name $etlPath --file-size 256 --log-mode circular | Out-Null
        if ($LASTEXITCODE -ne 0) { throw "Packet Monitor could not start (exit code $LASTEXITCODE)." }
    } catch {
        # Do not poison the next run with a filter when capture startup fails.
        [void](Invoke-PktMonQuiet @('stop'))
        [void](Invoke-PktMonQuiet @('filter', 'remove'))
        throw
    }
    $script:captureStarted = $true
    Add-Marker 'capture_started' 'scope=all UDP until private-match endpoint is identified'
}

function Set-CaptureEndpoint($endpoint) {
    $script:gameEndpoint = $endpoint
    $script:activeLog = $endpoint.Log
    $script:autoStopAt = [DateTimeOffset]::Now.AddSeconds(45)
    Add-Marker 'endpoint_identified' ("endpoint={0}:{1}" -f $endpoint.IP, $endpoint.Port)
    [ordered]@{
        started = [DateTimeOffset]::Now.ToString('o')
        gameEndpoint = "{0}:{1}" -f $endpoint.IP, $endpoint.Port
        rocketLeagueLog = $endpoint.Log
        captureScope = 'Temporary lobby UDP capture; analysis is narrowed to the private-match GameURL endpoint'
        includesPreHandshakeTraffic = $true
    } | ConvertTo-Json | Set-Content -LiteralPath $sessionPath -Encoding utf8
}

function Stop-NarrowCapture {
    if ($script:captureStopped) { return }
    $script:captureStopped = $true
    if ($script:captureStarted) {
        Add-Marker 'capture_stopped'
        [void](Invoke-PktMonQuiet @('stop'))
        & pktmon etl2pcap $etlPath --out $pcapPath | Out-Null
        & pktmon etl2txt $etlPath --out $textPath --timestamp --verbose --hex | Out-Null
        [void](Invoke-PktMonQuiet @('filter', 'remove'))
    }
}

$form = [Windows.Forms.Form]::new()
$form.Text = 'RocketSwap Private-Match UDP Diagnostic'
$form.Size = [Drawing.Size]::new(560, 245)
$form.StartPosition = 'CenterScreen'
$form.TopMost = $true
$form.FormBorderStyle = 'FixedDialog'
$form.MaximizeBox = $false

$status = [Windows.Forms.Label]::new()
$status.Location = [Drawing.Point]::new(20, 18)
$status.Size = [Drawing.Size]::new(505, 58)
$status.Text = 'Capturing lobby UDP now. Waiting for a new Rocket League private match...'
$form.Controls.Add($status)

$help = [Windows.Forms.Label]::new()
$help.Location = [Drawing.Point]::new(20, 78)
$help.Size = [Drawing.Size]::new(505, 50)
$help.Text = 'If a match is already active, score once after the endpoint appears so the capture includes a server-driven respawn. Otherwise join a NEW private match. The capture saves automatically.'
$form.Controls.Add($help)

$stopButton = [Windows.Forms.Button]::new()
$stopButton.Text = 'Stop and Save Now'
$stopButton.Location = [Drawing.Point]::new(360, 135)
$stopButton.Size = [Drawing.Size]::new(150, 34)
$stopButton.Add_Click({ $form.Close() })
$form.Controls.Add($stopButton)

$outputLabel = [Windows.Forms.Label]::new()
$outputLabel.Location = [Drawing.Point]::new(20, 142)
$outputLabel.Size = [Drawing.Size]::new(325, 42)
$outputLabel.Text = "Output: $sessionDirectory"
$form.Controls.Add($outputLabel)

$timer = [Windows.Forms.Timer]::new()
$timer.Interval = 500
$timer.Add_Tick({
    if ($null -ne $script:gameEndpoint) {
        $remaining = [Math]::Max(0, [Math]::Ceiling(($script:autoStopAt - [DateTimeOffset]::Now).TotalSeconds))
        $status.Text = "Private match found: $($script:gameEndpoint.IP):$($script:gameEndpoint.Port) - $remaining seconds remaining"
        if ($remaining -le 0) {
            Add-Marker 'initial_replication_window_complete'
            $form.Close()
        }
        return
    }
    if ($script:captureStarting) { return }
    try {
        $endpoint = Find-NewGameEndpoint
        if ($null -eq $endpoint) {
            $endpoint = Find-ActiveExistingGameEndpoint
        }
        if ($null -ne $endpoint) {
            $script:captureStarting = $true
            Set-CaptureEndpoint $endpoint
            $status.Text = "Private match found: $($endpoint.IP):$($endpoint.Port)"
        }
    } catch {
        $timer.Stop()
        $status.Text = "Capture could not start: $($_.Exception.Message)"
        Add-Marker 'capture_error' $_.Exception.Message
    } finally {
        if (-not $script:captureStarted) {
            $script:captureStarting = $false
        }
    }
})
$script:captureStarting = $true
Start-BroadCapture
$script:captureStarting = $false
$timer.Start()

$form.Add_FormClosing({
    $timer.Stop()
    Stop-NarrowCapture
})

try {
    [void]$form.ShowDialog()
} finally {
    Stop-NarrowCapture
    $timer.Dispose()
    $form.Dispose()
}
