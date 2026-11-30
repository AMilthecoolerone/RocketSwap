param(
    [ValidateSet('EXPORT','IMPORT')][string]$Action='EXPORT',
    [string]$PayloadPath,
    [Parameter(Mandatory=$true)][string]$OutputPath
)
$ErrorActionPreference='Stop'
$presetWorkspace=[IO.Path]::GetFullPath((Split-Path (Split-Path $PSScriptRoot -Parent) -Parent)).TrimEnd('\')+'\'
$presetOutput=[IO.Path]::GetFullPath($OutputPath)
if(!$presetOutput.StartsWith($presetWorkspace,[StringComparison]::OrdinalIgnoreCase)){throw 'Output must remain inside the workspace.'}
if(!(Get-Process RocketLeague -ErrorAction SilentlyContinue)){throw 'Rocket League is not running.'}
$presetPayload=''
if($Action -eq 'IMPORT'){$presetPayload=[IO.File]::ReadAllText([IO.Path]::GetFullPath($PayloadPath)).Trim();if($presetPayload.Length -gt 12000 -or $presetPayload.Contains('|')){throw 'Invalid bounded preset payload.'}}
$presetNonce=[Guid]::NewGuid().ToString('N')
$presetCommand="RSP1|$presetNonce|$Action|$presetPayload"
$presetPrefix="RSPR1|$presetNonce|"
$presetPrevious=Get-Clipboard -Raw
Set-Clipboard -Value $presetCommand
try {
    $presetDeadline=[DateTime]::UtcNow.AddSeconds(90)
    while([DateTime]::UtcNow -lt $presetDeadline){
        Start-Sleep -Milliseconds 100
        $presetReply=Get-Clipboard -Raw
        if($presetReply -and $presetReply.StartsWith($presetPrefix)){
            if($presetReply.Length -gt 256000){throw 'Oversized response.'}
            $presetJson=$presetReply.Substring($presetPrefix.Length)
            $presetResult=$presetJson | ConvertFrom-Json
            [IO.File]::WriteAllText($presetOutput,$presetJson)
            $presetResult | Select-Object success,verified,restored,error,missing | ConvertTo-Json -Depth 4
            return
        }
    }
    throw 'The game did not return the preset response.'
} finally {
    $presetCurrent=Get-Clipboard -Raw
    if($presetCurrent -eq $presetCommand -or ($presetCurrent -and $presetCurrent.StartsWith($presetPrefix))){Set-Clipboard -Value $presetPrevious}
}
