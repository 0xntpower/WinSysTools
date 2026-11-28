# iconsext 20,000-icon scan (N-H3, T-H6). iconsextTests --perf builds one file
# holding 20,000 icon groups, scans it with the tool's own scanner, extracts both
# previews per group and fills two image lists that grow by kPreviewListGrow,
# as the frame does. Growth steps are structural (20,000 / 1024 rounds up to
# 20, where the old step of 16 made 1,250). The time covers scan, extraction
# and image-list growth.
param([Parameter(Mandatory)][string]$Root)
$ErrorActionPreference = 'Stop'
$proj = Join-Path $PSScriptRoot '..\iconsextTests.vcxproj'
$b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform Win32 -Root $Root
if (-not $b.Ok) { throw "iconsextTests did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'iconsextTests.exe'
Assert-Release $exe
$r = Invoke-Quiet -Exe $exe -Arguments @('--perf', '20000') -Timeout 600
if ($r.Exit -ne 0 -or $r.TimedOut -or $r.Dialogs.Count) { throw "iconsextTests --perf failed: exit $($r.Exit) timeout $($r.TimedOut) $($r.StdOut)" }
$seconds = if ($r.StdOut -match 'seconds=([\d.]+)') { [double]$Matches[1] } else { throw "no seconds in: $($r.StdOut)" }
$steps = if ($r.StdOut -match 'growsteps=(\d+)') { [int]$Matches[1] } else { throw "no growsteps in: $($r.StdOut)" }
[pscustomobject]@{ Metric = 'iconsext.Scan20k.Seconds'; Value = $seconds; Unit = 's' }
[pscustomobject]@{ Metric = 'iconsext.Scan20k.GrowSteps'; Value = $steps; Unit = 'steps' }
