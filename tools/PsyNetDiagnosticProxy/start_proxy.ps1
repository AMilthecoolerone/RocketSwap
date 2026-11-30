param(
    [Parameter(Mandatory = $false)]
    [ValidateRange(1, 2147483647)]
    [int]$TrackedProduct = 3239
)

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    throw 'Port 443 requires an Administrator PowerShell window. No certificate or hosts changes were made.'
}

$projectRoot = [System.IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..'))
$certificate = Join-Path $projectRoot '.reference-rlapi\tools\mitm\server.crt'
$privateKey = Join-Path $projectRoot '.reference-rlapi\tools\mitm\server.key'
$executable = Join-Path $PSScriptRoot 'PsyNetDiagnosticProxy.exe'

if (-not (Test-Path -LiteralPath $certificate) -or -not (Test-Path -LiteralPath $privateKey)) {
    throw 'The rlapi diagnostic certificate/key pair was not found.'
}
if (-not (Test-Path -LiteralPath $executable)) {
    throw 'PsyNetDiagnosticProxy.exe was not found. Build the Go project first.'
}

& $executable `
    -tracked-product $TrackedProduct `
    -cert $certificate `
    -key $privateKey `
    -log-dir (Join-Path $PSScriptRoot 'logs')
