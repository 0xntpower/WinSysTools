# Builds every configuration of every src\**\*.vcxproj, as each project file
# declares them, with /t:Rebuild so every translation unit compiles and every
# warning shows. Outputs and intermediates go under -Out through the
# RewsBuildRoot property (see Directory.Build.props), never into the tree.
# Project references and post-build events run as in a normal build.
#
# Projects under the same src\<Tool>\ folder build one after another, because
# AdInsight builds AdInsightDll as a reference and embeds the copy it leaves in
# src\AdInsight\res\. Folders build in parallel.
#
# Fails (exit 1) on any error or warning in any configuration that is not on
# the known-failure list, then runs check-hardening.ps1 over the outputs.
param(
    [string]$Out = (Join-Path $env:TEMP 'rews-build'),
    [int]$Throttle = 8,
    [string[]]$Only = @()
)
$ErrorActionPreference = 'Stop'
$repo = Split-Path $PSScriptRoot -Parent

# Configurations that are known to fail, with the reason and the owning row.
# A listed configuration that passes is reported so the entry can be removed.
$knownFailures = @{
    'PsKill|Debug|Win32'   = 'ProcessSnapshot.h static_asserts hold only the x64 layout (G7 row T-H4)'
    'PsKill|Release|Win32' = 'ProcessSnapshot.h static_asserts hold only the x64 layout (G7 row T-H4)'
}

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$msbuild = & $vswhere -latest -version '[17.14,18.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATL `
    -find 'MSBuild\Current\Bin\MSBuild.exe' | Select-Object -First 1
if (-not $msbuild) { throw 'No VS 2022 17.14 MSBuild with the v143 tools and ATL was found.' }

foreach ($d in 'out', 'obj', 'logs') { Remove-Item (Join-Path $Out $d) -Recurse -Force -ErrorAction SilentlyContinue }
New-Item -ItemType Directory -Force (Join-Path $Out 'logs') | Out-Null

$src = Join-Path $repo 'src'
$jobs = foreach ($proj in Get-ChildItem $src -Recurse -Filter *.vcxproj) {
    if ($Only.Count -and $Only -notcontains $proj.BaseName) { continue }
    $xml = [xml](Get-Content $proj.FullName -Raw)
    $group = $proj.FullName.Substring($src.Length + 1).Split('\')[0]
    foreach ($c in $xml.Project.ItemGroup.ProjectConfiguration | Where-Object { $_ }) {
        $conf, $plat = $c.Include -split '\|'
        [pscustomobject]@{ Group = $group; Proj = $proj.FullName; Name = $proj.BaseName; Conf = $conf; Plat = $plat }
    }
}

$results = $jobs | Group-Object Group | ForEach-Object -ThrottleLimit $Throttle -Parallel {
    $root = $using:Out
    $mb = $using:msbuild
    foreach ($j in $_.Group) {
        $tag = "$($j.Name)_$($j.Plat)_$($j.Conf)"
        $log = Join-Path $root "logs\$tag.log"
        & $mb $j.Proj /nologo /m:1 /nr:false /v:q /t:Rebuild `
            "/p:Configuration=$($j.Conf)" "/p:Platform=$($j.Plat)" `
            "/p:RewsBuildRoot=$root" /p:IgnoreWarnIntDirInTempDetected=true `
            "/flp:LogFile=$log;Verbosity=normal" *> $null
        $rc = $LASTEXITCODE
        $lines = @(Get-Content $log -ErrorAction SilentlyContinue)
        $warn = @($lines | Where-Object { $_ -match ':\s*warning\s+[A-Z]+\d+' } | ForEach-Object { $_.Trim() } | Sort-Object -Unique)
        $err = @($lines | Where-Object { $_ -match ':\s*(fatal )?error\s+[A-Z]+\d+' } | ForEach-Object { $_.Trim() } | Sort-Object -Unique)
        [pscustomobject]@{ Key = "$($j.Name)|$($j.Conf)|$($j.Plat)"; Tag = $tag; Exit = $rc; Warnings = $warn.Count; Errors = $err.Count
            First = (@($err) + @($warn) | Select-Object -First 3) -join ' || ' }
    }
} | Sort-Object Tag

$results | Select-Object Tag, Exit, Warnings, Errors, First | Export-Csv -NoTypeInformation (Join-Path $Out 'matrix.csv')

$failed = 0
foreach ($r in $results) {
    $clean = $r.Exit -eq 0 -and $r.Warnings -eq 0 -and $r.Errors -eq 0
    $known = $knownFailures[$r.Key]
    if ($clean -and $known) { Write-Host "NOW PASSES $($r.Tag), remove it from the known-failure list" }
    elseif (-not $clean -and $known) { Write-Host "KNOWN $($r.Tag): $known" }
    elseif (-not $clean) { Write-Host "FAIL $($r.Tag) exit=$($r.Exit) warnings=$($r.Warnings) errors=$($r.Errors): $($r.First)"; $failed++ }
}
$passed = @($results | Where-Object { $_.Exit -eq 0 -and $_.Warnings -eq 0 -and $_.Errors -eq 0 }).Count
Write-Host "matrix: $passed of $($results.Count) configurations clean, $failed unexpected failures, logs in $Out\logs"

& (Join-Path $PSScriptRoot 'check-hardening.ps1') -Path (Join-Path $Out 'out')
$hardening = $LASTEXITCODE
if ($failed -or $hardening) { exit 1 }
