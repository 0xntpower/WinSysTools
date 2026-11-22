# snapshots.ps1 -- Process Explorer handle snapshots per action (T-H6).
#
# Structural, so it counts calls instead of timing them. ProcessExplorerTests
# --probe runs Find once over the live process list and then five refresh ticks
# of the real frame with a process selected in the Handles view, counting every
# SystemExtendedHandleInformation snapshot through the test seam.
#   Find.HandleSnapshots         one per search, whatever the process count (P-C1)
#   LowerPane.SnapshotsPerTick   none, the lower pane follows the selection (P-H1)
param([Parameter(Mandatory)][string]$Root)
$ErrorActionPreference = 'Stop'
$proj = Join-Path $PSScriptRoot '..\ProcessExplorerTests.vcxproj'
$b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { throw "ProcessExplorerTests did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'ProcessExplorerTests.exe'
Assert-Release $exe
$r = Invoke-Quiet -Exe $exe -Arguments @('--probe') -Timeout 120
if ($r.Exit -ne 0 -or @($r.Dialogs).Count -gt 0 -or $r.TimedOut) { throw "probe run failed: exit $($r.Exit) $($r.Dialogs -join '; ')" }
foreach ($line in ($r.StdOut -split "`r?`n")) {
    if ($line -match '^(Find\.HandleSnapshots|LowerPane\.SnapshotsPerTick)=(\d+)$') {
        [pscustomobject]@{ Metric = "ProcessExplorer.$($Matches[1])"; Value = [int]$Matches[2]; Unit = 'calls' }
    }
}
