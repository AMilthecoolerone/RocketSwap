param([string]$Java='',
      [string]$AssetsRoot = (Join-Path (Split-Path (Split-Path $PSScriptRoot)) 'assets'))
$ErrorActionPreference='Stop'
if (-not $Java) {
    $javaCommand = Get-Command java.exe -ErrorAction SilentlyContinue
    if ($javaCommand) { $Java = $javaCommand.Source }
}
if (-not $Java -or -not (Test-Path -LiteralPath $Java -PathType Leaf)) {
    throw 'Java was not found. Install Java or pass -Java with the java.exe path.'
}
if (Get-Process -Name 'RocketSwap.NativeAvatar' -ErrorAction SilentlyContinue) {
    throw 'Close the game and wait for native-avatar recovery before rebuilding the helper.'
}
$root=Split-Path (Split-Path $PSScriptRoot)
$compiler=Join-Path $root 'tools/live-preset-ui/inputs/compiler'
$arguments=@('-jar','asc.jar','-AS3','-strict','-optimize')
Get-ChildItem -LiteralPath $compiler -Filter 'playerglobal-*.abc' | ForEach-Object {$arguments+=@('-import',$_.Name)}
$arguments+=(Join-Path $PSScriptRoot 'NativeAvatar.as')
Push-Location $compiler
try { & $Java @arguments; if($LASTEXITCODE -ne 0){throw 'Native avatar ActionScript compilation failed'} }
finally { Pop-Location }
$developerArgs=@('-jar','asc.jar','-AS3','-strict','-optimize')
Get-ChildItem -LiteralPath $compiler -Filter 'playerglobal-*.abc' | ForEach-Object {$developerArgs+=@('-import',$_.Name)}
$developerArgs+=(Join-Path $PSScriptRoot 'DeveloperTitle.as')
Push-Location $compiler
try { & $Java @developerArgs; if($LASTEXITCODE -ne 0){throw 'Developer title compilation failed'} }
finally { Pop-Location }
$underglowArgs=@('-jar','asc.jar','-AS3','-strict','-optimize')
Get-ChildItem -LiteralPath $compiler -Filter 'playerglobal-*.abc' | ForEach-Object {$underglowArgs+=@('-import',$_.Name)}
$underglowArgs+=(Join-Path $PSScriptRoot 'NativeUnderGlowStock.as')
Push-Location $compiler
try { & $Java @underglowArgs; if($LASTEXITCODE -ne 0){throw 'Native underglow compilation failed'} }
finally { Pop-Location }
$instantArgs=@('-jar','asc.jar','-AS3','-strict','-optimize')
Get-ChildItem -LiteralPath $compiler -Filter 'playerglobal-*.abc' | ForEach-Object {$instantArgs+=@('-import',$_.Name)}
$instantArgs+=(Join-Path $PSScriptRoot 'InstantSuite.as')
Push-Location $compiler
try { & $Java @instantArgs; if($LASTEXITCODE -ne 0){throw 'Instant Suite compilation failed'} }
finally { Pop-Location }
Push-Location $root
try {
    python -m PyInstaller --noconfirm --clean `
        --distpath (Join-Path $AssetsRoot 'tools/native-avatar/runtime') --workpath build/native-avatar `
        (Join-Path $PSScriptRoot 'RocketSwap.NativeAvatar.spec')
    if($LASTEXITCODE -ne 0){throw 'Native avatar helper packaging failed'}
} finally { Pop-Location }
