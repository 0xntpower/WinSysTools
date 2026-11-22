# HeapMemView heap walk (N-H1, T-H6). HeapMemViewTests --perf starts a helper
# with a private heap of 1,000,000 blocks and scans it with the original's
# algorithm (one ReadProcessMemory per entry) and with the rebuild's walker, which
# must list the same blocks. Then it scans a helper whose LastValidEntry points
# far past its segment. Reads per entry is structural, the times are wall clock.
param([Parameter(Mandatory)][string]$Root)
$ErrorActionPreference = 'Stop'
$proj = Join-Path $PSScriptRoot '..\HeapMemViewTests.vcxproj'
$b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { throw "HeapMemViewTests did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'HeapMemViewTests.exe'
Assert-Release $exe
$r = Invoke-Quiet -Exe $exe -Arguments @('--perf') -Timeout 600
if ($r.Exit -ne 0 -or $r.TimedOut -or $r.Dialogs.Count) { throw "HeapMemViewTests --perf failed: exit $($r.Exit) timeout $($r.TimedOut) $($r.StdOut)" }
function Get-Value([string]$name) {
    if ($r.StdOut -match "(?m)^$name=([\d.]+)") { return [double]$Matches[1] }
    throw "no $name in: $($r.StdOut)"
}
[pscustomobject]@{ Metric = 'HeapMemView.Scan1M.ReadsPerEntry'; Value = (Get-Value 'readsPerEntry'); Unit = 'reads' }
[pscustomobject]@{ Metric = 'HeapMemView.Scan1M.Seconds'; Value = (Get-Value 'scanSeconds'); Unit = 's' }
[pscustomobject]@{ Metric = 'HeapMemView.CorruptLastValidEntry.Seconds'; Value = (Get-Value 'corruptSeconds'); Unit = 's' }
