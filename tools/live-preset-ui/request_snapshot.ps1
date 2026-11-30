param([Parameter(Mandatory=$true)][string]$OutputPath,[ValidateSet('Snapshot','ColorCheck','Inspect','EquipCheck')][string]$Kind='Snapshot')
$ErrorActionPreference='Stop'
if (-not (Get-Process -Name RocketLeague -ErrorAction SilentlyContinue)) {
    throw 'Rocket League must be running for the native UI data request.'
}
$taskOutput=[IO.Path]::GetFullPath($OutputPath)
$taskWorkspace=[IO.Path]::GetFullPath((Split-Path -Parent (Split-Path -Parent $PSScriptRoot))).TrimEnd('\')+'\'
if (-not $taskOutput.StartsWith($taskWorkspace,[StringComparison]::OrdinalIgnoreCase)) {
    throw 'Diagnostic output must stay inside the workspace.'
}
$taskPrefix='RSUI-SNAPSHOT-RESULT-20261012:'
$taskCommand=switch($Kind){'ColorCheck' {'RSUI-COLORCHECK-20261012'} 'Inspect' {'RSUI-INSPECT-20261012'} 'EquipCheck' {'RSUI-EQUIPCHECK-20261012'} default {'RSUI-SNAPSHOT-20261012'}}
Set-Clipboard -Value $taskCommand
$taskUntil=(Get-Date).AddSeconds($(if($Kind -eq 'Inspect'){45}else{15}))
while ((Get-Date) -lt $taskUntil) {
    Start-Sleep -Milliseconds 250
    $taskText=Get-Clipboard -Raw -ErrorAction SilentlyContinue
    if ($taskText -and $taskText.StartsWith($taskPrefix,[StringComparison]::Ordinal)) {
        if ($taskText.Length -gt 128000+$taskPrefix.Length) {throw 'Native UI response exceeded its bound.'}
        $taskPayload=$taskText.Substring($taskPrefix.Length)
        $taskData=ConvertFrom-Json -InputObject $taskPayload
        if ($Kind -eq 'ColorCheck' -and $taskData.kind -ne 'colorcheck') {throw 'Unexpected native UI response kind.'}
        if ($Kind -eq 'Inspect' -and $taskData.kind -ne 'inspect') {throw 'Unexpected native UI response kind.'}
        if ($Kind -eq 'EquipCheck' -and $taskData.kind -ne 'equipcheck') {throw 'Unexpected native UI response kind.'}
        [IO.File]::WriteAllText($taskOutput,$taskPayload,[Text.UTF8Encoding]::new($false))
        $taskText=$null
        $taskPayload=$null
        Write-Output 'Native UI response received and saved.'
        exit 0
    }
    $taskText=$null
}
throw 'The native UI did not return the diagnostic data. No equipment was changed.'
