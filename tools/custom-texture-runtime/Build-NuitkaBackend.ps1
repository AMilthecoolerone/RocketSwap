param(
    [string]$Python = "",
    [string[]]$PythonArgs = @(),
    [ValidateSet("Debug", "Release")]
    [string]$Configuration = "Release",
    [switch]$InstallDependencies,
    [switch]$BuildApp,
    [ValidateSet("All", "CustomTexture", "TitleManager", "ItemManager", "ItemIconExtractor", "HudTitlePatcher", "PaintedItemsPatcher", "BodyTrimColorPatcher", "BoostColorPatcher", "RankSpoofing", "IntroLogoPatcher", "CarColorsPatcher")]
    [string]$Target = "All",
    [switch]$Clean
)

$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent $MyInvocation.MyCommand.Path
$compiledRoot = Join-Path $repoRoot "BackendCompiled"
$projectPath = Join-Path $repoRoot "Rocket Swap.csproj"

function Assert-UnderRepo {
    param([string]$Path)

    $resolvedRepo = [System.IO.Path]::GetFullPath($repoRoot).TrimEnd(
        [System.IO.Path]::DirectorySeparatorChar,
        [System.IO.Path]::AltDirectorySeparatorChar
    ) + [System.IO.Path]::DirectorySeparatorChar

    $resolvedPath = [System.IO.Path]::GetFullPath($Path)
    if (-not $resolvedPath.StartsWith($resolvedRepo, [System.StringComparison]::OrdinalIgnoreCase)) {
        throw "Refusing to touch path outside the repo: $resolvedPath"
    }
}

function Invoke-BackendPython {
    param([string[]]$Arguments)

    & $Python @PythonArgs @Arguments
    if ($LASTEXITCODE -ne 0) {
        throw "Python command failed: $Python $($PythonArgs -join ' ') $($Arguments -join ' ')"
    }
}

function Test-BackendPython {
    param(
        [string]$Command,
        [string[]]$Arguments = @()
    )

    try {
        $check = "import sys; v=sys.version_info; ok=(v.major == 3 and 10 <= v.minor <= 13 and v.releaselevel == 'final' and sys.maxsize > 2**32); print('1' if ok else '0')"
        $allArguments = @($Arguments) + @("-c", $check)
        $quotedArguments = $allArguments | ForEach-Object {
            $argument = if ($_ -eq $null) { "" } else { [string]$_ }
            '"' + ($argument -replace '"', '\"') + '"'
        }

        $psi = New-Object System.Diagnostics.ProcessStartInfo
        $psi.FileName = $Command
        $psi.Arguments = ($quotedArguments -join " ")
        $psi.RedirectStandardOutput = $true
        $psi.RedirectStandardError = $true
        $psi.UseShellExecute = $false
        $psi.CreateNoWindow = $true

        $process = [System.Diagnostics.Process]::Start($psi)
        $output = $process.StandardOutput.ReadToEnd()
        $process.StandardError.ReadToEnd() | Out-Null
        $process.WaitForExit()
        if ($process.ExitCode -ne 0) {
            return $false
        }

        return (($output -split "`r?`n") | Where-Object { -not [string]::IsNullOrWhiteSpace($_) } | Select-Object -Last 1) -eq "1"
    }
    catch {
        return $false
    }
}

function Resolve-BackendPython {
    if (-not [string]::IsNullOrWhiteSpace($Python)) {
        if (-not (Test-Path -LiteralPath $Python -PathType Leaf)) {
            throw "Configured Python was not found: $Python"
        }

        if ([System.IO.Path]::GetFullPath($Python).IndexOf("RocketSwapApp\Backend\python", [System.StringComparison]::OrdinalIgnoreCase) -ge 0) {
            throw "Do not use Rocket Swap's embedded portable Python to build with Nuitka. Install a normal 64-bit Python from python.org and pass that python.exe path."
        }

        return
    }

    $candidateList = @()

    if (-not [string]::IsNullOrWhiteSpace($env:ROCKETSWAP_BUILD_PYTHON)) {
        $candidateList += [pscustomobject]@{ Command = $env:ROCKETSWAP_BUILD_PYTHON; Arguments = @() }
    }

    $candidateList += [pscustomobject]@{
        Command = Join-Path $repoRoot ".venv\Scripts\python.exe"
        Arguments = @()
    }

    $candidateList += [pscustomobject]@{ Command = "py"; Arguments = @("-3.13") }
    $candidateList += [pscustomobject]@{ Command = "py"; Arguments = @("-3.12") }
    $candidateList += [pscustomobject]@{ Command = "py"; Arguments = @("-3.11") }
    $candidateList += [pscustomobject]@{ Command = "py"; Arguments = @("-3.10") }
    $candidateList += [pscustomobject]@{ Command = "python"; Arguments = @() }
    $candidateList += [pscustomobject]@{ Command = "python3"; Arguments = @() }

    foreach ($candidate in $candidateList) {
        if (Test-BackendPython -Command $candidate.Command -Arguments $candidate.Arguments) {
            $script:Python = $candidate.Command
            $script:PythonArgs = @($candidate.Arguments)
            Write-Host "Using Python: $script:Python $($script:PythonArgs -join ' ')"
            return
        }
    }

    $localPython313 = Join-Path $env:LOCALAPPDATA "Programs\Python\Python313\python.exe"
    if (Test-Path -LiteralPath $localPython313 -PathType Leaf) {
        $script:Python = $localPython313
        $script:PythonArgs = @()
        Write-Host "Using Python fallback: $script:Python"
        return
    }

    throw "No usable developer Python was found. Install a final 64-bit Python 3.13, 3.12, or 3.11 from python.org, then rerun this script or pass -Python `"C:\Path\To\python.exe`". Do not use beta/dev Python or Rocket Swap's embedded portable Python for Nuitka builds."
}

function Invoke-NuitkaTarget {
    param(
        [string]$Script,
        [string]$ModulePath,
        [string[]]$ExtraOptions = @(),
        [switch]$MinimalRuntime
    )

    $scriptPath = Join-Path $repoRoot $Script
    $moduleRoot = Join-Path $repoRoot $ModulePath
    Assert-UnderRepo $scriptPath
    Assert-UnderRepo $moduleRoot

    if (-not (Test-Path -LiteralPath $scriptPath -PathType Leaf)) {
        throw "Python script not found: $scriptPath"
    }

    $oldPythonPath = $env:PYTHONPATH
    try {
        $env:PYTHONPATH = if ([string]::IsNullOrWhiteSpace($oldPythonPath)) {
            $moduleRoot
        }
        else {
            "$moduleRoot;$oldPythonPath"
        }

        Write-Host ""
        Write-Host "Compiling $Script"
        $nuitkaArgs = @(
            "-m", "nuitka",
            "--standalone",
            "--follow-imports",
            "--assume-yes-for-downloads",
            "--remove-output",
            "--output-dir=$compiledRoot",
            "--python-flag=no_docstrings",
            "--python-flag=no_asserts"
        )
        if (-not $MinimalRuntime) {
            $nuitkaArgs += @(
                "--include-module=rl_upk_editor",
                "--include-package=cryptography"
            )
        }
        $nuitkaArgs += $ExtraOptions + @($scriptPath)

        Invoke-BackendPython $nuitkaArgs
    }
    finally {
        $env:PYTHONPATH = $oldPythonPath
    }
}

function Should-BuildTarget {
    param([string]$Name)
    return $Target -eq "All" -or $Target -eq $Name
}

Assert-UnderRepo $compiledRoot
Resolve-BackendPython

if ($InstallDependencies) {
    Invoke-BackendPython @(
        "-m", "pip", "install", "--upgrade",
        "nuitka",
        "ordered-set",
        "Pillow",
        "cryptography"
    )
}

if ($Clean -and (Test-Path -LiteralPath $compiledRoot)) {
    Remove-Item -LiteralPath $compiledRoot -Recurse -Force
}

New-Item -ItemType Directory -Path $compiledRoot -Force | Out-Null

if (Should-BuildTarget "CustomTexture") {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_custom_texture_injector.py" `
        -ModulePath "Backend" `
        -ExtraOptions @("--include-package=PIL", "--include-module=PIL.DdsImagePlugin")
}

if (Should-BuildTarget "TitleManager") {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_title_manager.py" `
        -ModulePath "Backend"
}

if (Should-BuildTarget "ItemManager") {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_item_manager.py" `
        -ModulePath "Backend"
}

if (Should-BuildTarget "ItemIconExtractor") {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_item_icon_extractor.py" `
        -ModulePath "Backend" `
        -ExtraOptions @("--include-package=PIL", "--include-module=PIL.DdsImagePlugin", "--include-module=rocketswap_custom_texture_injector")
}

if (Should-BuildTarget "HudTitlePatcher") {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_hud_title_patcher.py" `
        -ModulePath "Backend"
}

if ((Should-BuildTarget "PaintedItemsPatcher") -or (Should-BuildTarget "BodyTrimColorPatcher")) {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_painted_items_patcher.py" `
        -ModulePath "Backend"
}

if (Should-BuildTarget "BoostColorPatcher") {
    Invoke-NuitkaTarget `
        -Script "Backend\alpha_boost_color_patcher.py" `
        -ModulePath "Backend"
}

if (Should-BuildTarget "CarColorsPatcher") {
    Invoke-NuitkaTarget `
        -Script "Backend\rocketswap_car_colors_patcher.py" `
        -ModulePath "Backend"
}

if (Should-BuildTarget "RankSpoofing") {
    Invoke-NuitkaTarget `
        -Script "Backend\rank_spoof.py" `
        -ModulePath "Backend" `
        -ExtraOptions @("--include-package=PIL", "--include-module=PIL.DdsImagePlugin", "--include-module=abclib", "--include-module=rocketswap_custom_texture_injector")
}

if (Should-BuildTarget "IntroLogoPatcher") {
    Invoke-NuitkaTarget `
        -Script "Backend\intro_logo_patcher.py" `
        -ModulePath "Backend" `
        -ExtraOptions @("--include-package=PIL", "--include-module=PIL.DdsImagePlugin") `
        -MinimalRuntime
}

if ($BuildApp) {
    dotnet build $projectPath -c $Configuration -p:HidePythonSource=true
    if ($LASTEXITCODE -ne 0) {
        throw "dotnet build failed."
    }
}

Write-Host ""
Write-Host "Nuitka backend output:"
Write-Host $compiledRoot
Write-Host ""
Write-Host "Protected app build command:"
Write-Host "dotnet build `"$projectPath`" -c $Configuration -p:HidePythonSource=true"
