param(
    [Parameter(Mandatory = $true)]
    [string]$Event,

    [Parameter(Mandatory = $false)]
    [ValidateSet('true', 'false', 'unknown')]
    [string]$Visible = 'unknown'
)

$escapedEvent = [System.Uri]::EscapeDataString($Event)
$uri = "http://127.0.0.1:8877/mark?event=$escapedEvent"
if ($Visible -ne 'unknown') {
    $uri += "&visible=$Visible"
}
Invoke-RestMethod -Method Post -Uri $uri
