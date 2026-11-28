# flood.ps1 -- DebugView under a flood of debug output (T-H6, 2B.D-H1, 2B.D-H2).
#
# DebugViewTests --flood runs the real DBWIN capture, the batched hand-off and
# the LineStore in a message-only window, twice: one million sequenced lines
# with no history depth, then one million with a depth of 100,000. Each run is
# saved through SaveReport and read back.
#   DebugView.Flood.MissingLines          numbers absent from the save, no depth
#   DebugView.Flood.MissingLinesDepth100k numbers absent from the last 100,000
#   DebugView.Flood.WorstWmNullMs         the slowest WM_NULL round trip while
#                                         the lines arrived
# The capture uses the session's DBWIN objects, so another debug monitor running
# in the session at the same time makes this probe unreliable.
param([Parameter(Mandatory)][string]$Root, [long]$Lines = 1000000)
$ErrorActionPreference = 'Stop'
$proj = Join-Path $PSScriptRoot '..\DebugViewTests.vcxproj'
$b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { throw "DebugViewTests did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'DebugViewTests.exe'
Assert-Release $exe
$r = Invoke-Quiet -Exe $exe -Arguments @('--flood', "$Lines") -Timeout 900
if ($r.Exit -ne 0 -or @($r.Dialogs).Count -gt 0 -or $r.TimedOut) { throw "flood run failed: exit $($r.Exit) $($r.Dialogs -join '; ')" }
foreach ($line in ($r.StdOut -split "`r?`n")) {
    if ($line -match '^Flood\.(MissingLines|MissingLinesDepth100k)=(\d+)$') {
        [pscustomobject]@{ Metric = "DebugView.Flood.$($Matches[1])"; Value = [long]$Matches[2]; Unit = 'lines' }
    }
    elseif ($line -match '^Flood\.WorstWmNullMs=(\d+)$') {
        [pscustomobject]@{ Metric = 'DebugView.Flood.WorstWmNullMs'; Value = [long]$Matches[1]; Unit = 'ms' }
    }
}
