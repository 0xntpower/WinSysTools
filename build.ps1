# Builds every Release binary the way Visual Studio's Build Solution does.
# It builds the two solutions, not the project files, so each project gets the
# solution's configuration mapping and $(SolutionDir), and the outputs land
# where Visual Studio puts them: x64\Release and Release (Win32) under the
# repo root. No property is overridden, the settings are the projects' own
# plus Directory.Build.props and Directory.Build.targets.
#
#   .\build.ps1            incremental
#   .\build.ps1 -Rebuild   clean and build
param([switch]$Rebuild)
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -version '[17.14,18.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATL `
    -find 'MSBuild\Current\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'No VS 2022 17.14 MSBuild with the v143 tools and ATL was found.' }

$target = if ($Rebuild) { 'Rebuild' } else { 'Build' }
$failed = @()
foreach ($sln in 'rews.sln', 'sysinternals.sln') {
    foreach ($plat in 'x64', 'Win32') {
        Write-Host "== $sln Release|$plat"
        & $msbuild (Join-Path $PSScriptRoot $sln) /nologo /m /v:m "/t:$target" /p:Configuration=Release "/p:Platform=$plat"
        if ($LASTEXITCODE) { $failed += "$sln Release|$plat" }
    }
}

if ($failed) { Write-Host "FAILED: $($failed -join ', ')"; exit 1 }
foreach ($dir in 'x64\Release', 'Release') {
    $n = @(Get-ChildItem (Join-Path $PSScriptRoot $dir) -File | Where-Object Extension -in '.exe', '.dll').Count
    Write-Host "$n binaries in $(Join-Path $PSScriptRoot $dir)"
}
