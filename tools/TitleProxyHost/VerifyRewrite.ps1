param(
    [string]$InputJson = (Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) 'battlecars-upstream.json')
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$dependency = Join-Path $root 'assets\tools\title-proxy\Newtonsoft.Json.dll'
$assemblyPath = Join-Path $root 'assets\tools\title-proxy\RocketSwap.TitleProxyHost.dll'

Add-Type -Path $dependency
$assembly = [Reflection.Assembly]::LoadFrom($assemblyPath)
$configType = $assembly.GetType('Rocket_Swap.CatalogProxyConfig', $true)
$proxyType = $assembly.GetType('Rocket_Swap.TitleCatalogProxy', $true)
$flags = [Reflection.BindingFlags]'Static,Public,NonPublic'
$config = $configType.GetMethod('Parse', $flags).Invoke(
    $null,
    @('{"LocalLoadoutOverride":{"Enabled":true,"ProductIds":[6247,32,23]}}')
)
$method = $proxyType.GetMethods($flags) |
    Where-Object {
        $_.Name -eq 'TryRewriteCatalogJson' -and
        $_.GetParameters().Count -eq 4 -and
        $_.GetParameters()[1].ParameterType -eq $configType
    }
$sourceJson = [string](Get-Content -LiteralPath $InputJson -Raw)
$arguments = [object[]]@($sourceJson, $config.PSObject.BaseObject, $null, 0)
$rewritten = $method.Invoke($null, $arguments)
$document = $arguments[2] | ConvertFrom-Json

[pscustomobject]@{
    Rewritten = $rewritten
    Changed = $arguments[3]
    ProductsConfig = $document.ProductsConfig
} | ConvertTo-Json -Depth 12
