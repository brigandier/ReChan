param(
    [switch]$SkipTests,
    [switch]$SkipPackage,
    [switch]$RunEngineIntegration
)

$ErrorActionPreference = 'Stop'
$Root = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path
$ExpectedBranch = 'integration/upstream-v1.0.3'

function Require-ExitCode([string]$Operation) {
    if ($LASTEXITCODE -ne 0) {
        throw "$Operation failed (exit code $LASTEXITCODE)."
    }
}

Push-Location $Root
try {
    if ([Environment]::OSVersion.Platform -ne 'Win32NT') {
        throw 'The Windows build requires Visual Studio 2022 and MSBuild.'
    }

    $Head = (& git rev-parse HEAD).Trim()
    Require-ExitCode 'Git revision check'
    $Reference = (& git rev-parse "refs/remotes/origin/$ExpectedBranch").Trim()
    Require-ExitCode 'Integration branch check'
    if ($Head -ne $Reference) {
        throw "The checkout does not match origin/$ExpectedBranch. Fetch and prepare a new worktree."
    }

    $Changes = & git status --porcelain --untracked-files=no
    Require-ExitCode 'Working tree check'
    if ($Changes) {
        throw 'Tracked local changes were found. Use a clean integration worktree.'
    }

    $Premake = Get-Command premake5.exe -ErrorAction SilentlyContinue
    if ($Premake) {
        $PremakePath = $Premake.Source
    }
    else {
        $PremakePath = Join-Path $Root 'premake5.exe'
        if (-not (Test-Path -LiteralPath $PremakePath)) {
            $ToolDir = Join-Path $Root 'build\tools\premake-5.0.0'
            $PremakePath = Join-Path $ToolDir 'premake5.exe'
            if (-not (Test-Path -LiteralPath $PremakePath)) {
                New-Item -ItemType Directory -Force -Path $ToolDir | Out-Null
                $Archive = Join-Path $ToolDir 'premake-5.0.0-windows.zip'
                $Url = 'https://github.com/premake/premake-core/releases/download/v5.0.0/premake-5.0.0-windows.zip'
                $ExpectedHash = '15e63506eed5dfd526b96c8e957a7feff2be6cfe70f46e353bfe4813b82e2fdc'
                Write-Host 'Downloading Premake 5.0.0 from the official release...'
                try {
                    Invoke-WebRequest -Uri $Url -OutFile $Archive -UseBasicParsing
                    $ActualHash = (Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash.ToLowerInvariant()
                    if ($ActualHash -ne $ExpectedHash) {
                        throw 'Premake download failed SHA256 verification.'
                    }
                    Expand-Archive -LiteralPath $Archive -DestinationPath $ToolDir -Force
                }
                finally {
                    Remove-Item -LiteralPath $Archive -Force -ErrorAction SilentlyContinue
                }
                if (-not (Test-Path -LiteralPath $PremakePath)) {
                    throw 'Premake executable was not found in the verified release archive.'
                }
            }
        }
    }
    Write-Host "Using Premake: $PremakePath"

    $MSBuild = Get-Command MSBuild.exe -ErrorAction SilentlyContinue
    if ($MSBuild) {
        $MSBuildPath = $MSBuild.Source
    }
    else {
        $VSWhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
        if (-not (Test-Path -LiteralPath $VSWhere)) {
            throw 'Visual Studio 2022 with MSBuild was not found.'
        }
        $Found = @(& $VSWhere -latest -version '[17.0,18.0)' -products '*' -requires Microsoft.Component.MSBuild -find 'MSBuild\**\Bin\MSBuild.exe')
        if ($Found.Count -eq 0) {
            throw 'MSBuild for Visual Studio 2022 was not found.'
        }
        $MSBuildPath = $Found[0]
    }

    Write-Host "ReChan integration: $Head"
    Write-Host 'Generating Visual Studio 2022 projects...'
    & $PremakePath --tests vs2022
    Require-ExitCode 'Premake'

    $Solution = Join-Path $Root 'build\rechan.sln'
    if (-not (Test-Path -LiteralPath $Solution)) {
        throw "Solution not generated: $Solution"
    }

    Write-Host 'Compiling Release x64...'
    & $MSBuildPath $Solution '/m' '/t:Build' '/p:Configuration=Release' '/p:Platform=x64' '/verbosity:minimal'
    Require-ExitCode 'MSBuild'

    $Executable = Join-Path $Root 'bin\rechan.exe'
    if (-not (Test-Path -LiteralPath $Executable)) {
        throw "Executable not generated: $Executable"
    }

    if (-not $SkipTests) {
        if (-not (Get-Command python.exe -ErrorAction SilentlyContinue)) {
            throw 'Python is required by the repository validation scripts.'
        }

        Write-Host 'Checking Windows version metadata...'
        & (Join-Path $Root 'scripts\verify-win-version.ps1') -Exe 'bin/rechan.exe'

        Write-Host 'Running localization, diagnostics, input and support tests...'
        & (Join-Path $Root 'scripts\run-support-tests.ps1') -Exe 'bin/rechan.exe' -EngineIntegration:$RunEngineIntegration

        Write-Host 'Running OpenGL rendering tests...'
        & (Join-Path $Root 'scripts\run-renderer-tests.ps1') -Exe 'bin/rechan.exe'

        if (Test-Path -LiteralPath (Join-Path $Root 'res\RTARGET')) {
            Write-Host 'Running runtime integration tests...'
            & (Join-Path $Root 'scripts\run-runtime-tests.ps1') -Exe 'bin/rechan.exe'
        }
        else {
            Write-Warning 'Gameplay-data runtime tests skipped: original game assets are not present in this worktree.'
        }
    }
    else {
        Write-Warning 'Automated tests were skipped. This build has not been validated.'
    }

    if (-not $SkipPackage) {
        $Archive = Join-Path $Root 'shipping\rechan-win64-experimental.zip'
        if (Test-Path -LiteralPath $Archive) {
            throw "Existing package will not be overwritten: $Archive"
        }
        Write-Host 'Packaging the experimental Windows build...'
        & (Join-Path $Root 'scripts\pack-win64.ps1') -Root $Root -Experimental
        if (-not (Test-Path -LiteralPath $Archive)) {
            throw "Package not generated: $Archive"
        }
        Write-Host "Package: $Archive"
        Write-Host "SHA256: $((Get-FileHash -LiteralPath $Archive -Algorithm SHA256).Hash)"
    }

    Write-Host 'Build procedure completed. Gameplay and DualSense physical QA remain required.'
}
finally {
    Pop-Location
}
