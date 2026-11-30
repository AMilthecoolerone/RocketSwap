param([string]$Java='java')
$ErrorActionPreference='Stop'
if($Java -eq 'java') {
    $javaEightRoot=Join-Path $env:ProgramFiles 'Java'
    if(Test-Path -LiteralPath $javaEightRoot) {
        $javaEight=Get-ChildItem -LiteralPath $javaEightRoot -Directory | Where-Object {$_.Name -like 'jre1.8*' -or $_.Name -like 'jdk1.8*'} | Sort-Object Name -Descending | ForEach-Object {Join-Path $_.FullName 'bin/java.exe'} | Where-Object {Test-Path -LiteralPath $_} | Select-Object -First 1
        if($javaEight){$Java=$javaEight}
    }
}
$presetCompiler=Join-Path $PSScriptRoot 'inputs/compiler'
$presetArguments=@('-jar','asc.jar','-AS3','-strict')
Get-ChildItem -LiteralPath $presetCompiler -Filter 'playerglobal-*.abc' -File | ForEach-Object {$presetArguments+=@('-import',$_.Name)}
$presetArguments+=Join-Path $PSScriptRoot 'runtime/ReadOnlyProbe.as'
Push-Location $presetCompiler
try { & $Java @presetArguments; if($LASTEXITCODE -ne 0){throw 'Native preset compilation failed.'} }
finally { Pop-Location }
if(!(Test-Path (Join-Path $PSScriptRoot 'runtime/ReadOnlyProbe.abc'))){throw 'Native preset output is missing.'}
