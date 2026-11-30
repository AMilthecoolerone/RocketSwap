param([string]$Bridge = "$PSScriptRoot\RocketSwapTextureBridge\bin\Release\net10.0-windows\win-x64\RocketSwap.Textures.dll")

$ErrorActionPreference = 'Stop'
$root = Join-Path ([IO.Path]::GetTempPath()) ('RocketSwapRestoreTest-' + [guid]::NewGuid().ToString('N'))
New-Item -ItemType Directory -Path $root | Out-Null
function Invoke-Restore([string]$job) {
    if ([IO.Path]::GetExtension($Bridge) -eq '.dll') { & dotnet $Bridge --config $job | ConvertFrom-Json }
    else { & $Bridge --config $job | ConvertFrom-Json }
}
try {
    foreach ($case in @('original', 'patched', 'changed')) {
        $base = Join-Path $root $case
        $game = Join-Path $base 'CookedPCConsole'
        $backup = Join-Path $base 'Backup'
        New-Item -ItemType Directory -Path $game, $backup -Force | Out-Null
        $live = [byte[]](0, 0, 0, 0, 0, 0, 0, 0)
        $live[4] = switch ($case) { original { 1 } patched { 9 } changed { 7 } }
        [IO.File]::WriteAllBytes((Join-Path $game 'Textures7.tfc'), $live)
        [IO.File]::WriteAllBytes((Join-Path $backup 'Textures7_4_tfc.bin'), [byte[]](1))
        [IO.File]::WriteAllBytes((Join-Path $backup 'Textures7_4_tfc.patched.bin'), [byte[]](9))
        $job = Join-Path $base 'restore.json'
        @{ action = 'restore'; cookedDir = $game; backupDir = $backup } |
            ConvertTo-Json | Set-Content -LiteralPath $job -Encoding utf8
        $response = Invoke-Restore $job
        if ($LASTEXITCODE -ne 0 -or !$response.success) { throw "$case restore failed: $($response.message)" }
        $after = [IO.File]::ReadAllBytes((Join-Path $game 'Textures7.tfc'))[4]
        $wanted = if ($case -eq 'changed') { 7 } else { 1 }
        if ($after -ne $wanted) { throw "$case changed the live file incorrectly: $after" }
        if (Test-Path -LiteralPath (Join-Path $backup 'Textures7_4_tfc.bin')) {
            throw "$case left an active range backup"
        }
        if ($case -eq 'changed' -and !(Test-Path -LiteralPath (Join-Path $backup 'Superseded\Textures7_4_tfc.bin'))) {
            throw 'Changed range was not preserved for recovery'
        }
        Write-Output "PASS: $case ($($response.message))"
    }
    foreach ($case in @('original', 'patched', 'changed')) {
        $base = Join-Path $root ("package-$case")
        $game = Join-Path $base 'CookedPCConsole'
        $backup = Join-Path $base 'Backup'
        New-Item -ItemType Directory -Path $game, $backup -Force | Out-Null
        $original = [byte[]](1, 2, 3)
        $patched = [byte[]](9, 9, 9)
        $current = switch ($case) {
            original { $original }
            patched { $patched }
            changed { [byte[]](7, 7, 7) }
        }
        [IO.File]::WriteAllBytes((Join-Path $game 'skin_test.upk'), $current)
        [IO.File]::WriteAllBytes((Join-Path $backup 'skin_test.upk.full-package'), $original)
        [IO.File]::WriteAllText((Join-Path $backup 'skin_test.upk.full-package.patched.sha256'),
            [Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($patched)))
        $job = Join-Path $base 'restore.json'
        @{ action = 'restore'; cookedDir = $game; backupDir = $backup } |
            ConvertTo-Json | Set-Content -LiteralPath $job -Encoding utf8
        $response = Invoke-Restore $job
        if ($LASTEXITCODE -ne 0 -or !$response.success) { throw "$case package restore failed: $($response.message)" }
        $after = [IO.File]::ReadAllBytes((Join-Path $game 'skin_test.upk'))[0]
        $wanted = if ($case -eq 'changed') { 7 } else { 1 }
        if ($after -ne $wanted) { throw "$case changed the live package incorrectly: $after" }
        if (Test-Path -LiteralPath (Join-Path $backup 'skin_test.upk.full-package')) {
            throw "$case left an active package backup"
        }
        Write-Output "PASS: package $case ($($response.message))"
    }
    foreach ($case in @('uncommitted','patched','changed-tail','foreign-append','changed-package')) {
        $base = Join-Path $root ("isolated-$case")
        $game = Join-Path $base 'CookedPCConsole'
        $backup = Join-Path $base 'Backup'
        New-Item -ItemType Directory -Path $game,$backup -Force | Out-Null
        $prefix = [byte[]](1,2,3,4,5,6,7,8)
        $cache = [byte[]]($prefix + @(9))
        if($case -eq 'changed-tail') { $cache[8]=7 }
        if($case -eq 'foreign-append') { $cache=[byte[]]($cache + @(7)) }
        [IO.File]::WriteAllBytes((Join-Path $game 'Textures7.tfc'),$cache)
        foreach($name in @('APPENDLEN','APPENDSTART')) { '8' | Set-Content -LiteralPath (Join-Path $backup "Textures7_$name.txt") }
        '9' | Set-Content -LiteralPath (Join-Path $backup 'Textures7_APPENDFRONTIER.txt')
        $digest=[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData([byte[]](9)))
        ConvertTo-Json -InputObject @(@{offset=8L;size=1;sha256=$digest}) | Set-Content -LiteralPath (Join-Path $backup 'Textures7_ISOLATED_APPEND.json')
        $original = [byte[]](1,2,3)
        $patched = [byte[]](9,9,9)
        $current = if($case -eq 'patched'){$patched}elseif($case -eq 'changed-package'){[byte[]](7,7,7)}else{$original}
        [IO.File]::WriteAllBytes((Join-Path $game 'body_test.upk'),$current)
        [IO.File]::WriteAllBytes((Join-Path $backup 'body_test.upk.full-package'),$original)
        [IO.File]::WriteAllText((Join-Path $backup 'body_test.upk.full-package.patched.sha256'),[Convert]::ToHexString([Security.Cryptography.SHA256]::HashData($patched)))
        $job=Join-Path $base 'restore.json'
        @{action='restore';cookedDir=$game;backupDir=$backup} | ConvertTo-Json | Set-Content -LiteralPath $job -Encoding UTF8
        $response=Invoke-Restore $job
        if($LASTEXITCODE -ne 0 -or !$response.success){throw "Isolated $case recovery failed"}
        $wanted=if($case -in @('uncommitted','patched')){8}else{$cache.Length}
        if((Get-Item -LiteralPath (Join-Path $game 'Textures7.tfc')).Length -ne $wanted){throw "Isolated $case discarded foreign bytes or leaked our partial append"}
        $bytes=[IO.File]::ReadAllBytes((Join-Path $game 'Textures7.tfc'))
        if([Convert]::ToHexString($bytes[0..7]) -ne [Convert]::ToHexString($prefix)){throw 'Stock cache prefix changed during recovery'}
        if($wanted -ne 8 -and !(Test-Path -LiteralPath (Join-Path $backup 'Superseded/Textures7_ISOLATED_APPEND.json'))){throw 'Foreign append journal was not retained'}
        Write-Output "PASS: isolated $case (stock prefix and foreign edits preserved)"
    }
} finally {
    $resolved = [IO.Path]::GetFullPath($root)
    $temp = [IO.Path]::GetFullPath([IO.Path]::GetTempPath())
    if ($resolved.StartsWith($temp, [StringComparison]::OrdinalIgnoreCase)) {
        Remove-Item -LiteralPath $resolved -Recurse -Force
    }
}
