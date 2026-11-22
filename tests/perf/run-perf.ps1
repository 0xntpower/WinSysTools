# run-perf.ps1 -- the Release-only performance lane (T-H6).
#
# Probes are scripts: tests\perf\probes\*.ps1 and tests\<Tool>Tests\perf\*.ps1,
# or one file given with -Probe. A probe takes -Root (the build root), builds
# the Release binary it measures with Invoke-RewsBuild, calls Assert-Release on
# it, runs it only through Invoke-Quiet, and returns one object per metric:
#
#     [pscustomobject]@{ Metric = 'Strings.ConsoleOverFile'; Value = 1.4; Unit = 'ratio' }
#
# Each probe x.ps1 has its budget beside it in x.budget.psd1:
#
#     @{ Budgets = @{
#         'Strings.ConsoleOverFile' = @{ Max = 3.0; Unit = 'ratio'; Recorded = '2026-11-22 dev box, measured 1.4' }
#     } }
#
# A metric passes when Value <= Max. A metric with no budget fails and prints the
# measured value, so the first run tells the author what to record. Probes run
# one after another, since they time things.
# Exit 0 when every metric is within budget, 1 otherwise.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-perf'),
    [string]$Probe = ''
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
. (Join-Path $PSScriptRoot 'Perf.ps1')

$probes = if ($Probe) { @(Get-Item $Probe) } else {
    @(Get-ChildItem (Join-Path $PSScriptRoot 'probes') -Filter *.ps1 -ErrorAction SilentlyContinue) +
    @(Get-ChildItem $RewsTestsDir -Directory -Filter '*Tests' | ForEach-Object { Get-ChildItem (Join-Path $_.FullName 'perf') -Filter *.ps1 -ErrorAction SilentlyContinue })
}
$probes = @($probes | Where-Object { $_ -and $_.Name -notlike '*.budget.*' })
if (-not $probes.Count) { Write-Host 'run-perf: no probes yet (tests\perf\probes\*.ps1 or tests\<Tool>Tests\perf\*.ps1)'; exit 0 }

$fail = 0
foreach ($p in $probes) {
    $budgetFile = Join-Path $p.DirectoryName ($p.BaseName + '.budget.psd1')
    $budgets = if (Test-Path $budgetFile) { (Import-PowerShellDataFile $budgetFile).Budgets } else { @{} }
    try { $metrics = @(& $p.FullName -Root $Root) }
    catch { Write-Host "FAIL $($p.Name): $($_.Exception.Message)"; $fail++; continue }
    foreach ($m in $metrics | Where-Object { $_.Metric }) {
        $b = $budgets[$m.Metric]
        if (-not $b) { Write-Host "FAIL $($m.Metric) = $($m.Value) $($m.Unit): no budget in $(Split-Path $budgetFile -Leaf)"; $fail++; continue }
        $ok = [double]$m.Value -le [double]$b.Max
        if (-not $ok) { $fail++ }
        Write-Host ('{0} {1} = {2} {3} (budget {4}, recorded {5})' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $m.Metric, $m.Value, $m.Unit, $b.Max, $b.Recorded)
    }
}
Write-Host "run-perf: $($probes.Count) probes, $fail failed"
exit [int]($fail -ne 0)
