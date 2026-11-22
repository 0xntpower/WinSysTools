# HeapMemView integration case (N-H1, the worker scan, A-M5).
#
# HeapMemViewTests --drive starts a helper process with a private heap of 20,000
# blocks (every fifth freed), starts the tool on quietrun's hidden desktop, picks
# the helper in Select Process and reads "N Memory Blocks" from the status bar
# once the scan is in. The helper does not change its heaps, so with
# REWS_TARGETS set the original must report the same number. Every process here
# is one the test started. Exit 0 on pass, 1 on fail.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
$fail = 0
$targets = $env:REWS_TARGETS
$orig = if ($targets) { Join-Path $targets 'heapmemview-x64\HeapMemView.exe' } else { '' }
if ($orig -and -not (Test-Path $orig)) { $orig = '' }

function Build-One([string]$proj, [string]$label) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL HeapMemView integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}

$tool = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\HeapMemView\HeapMemView.vcxproj') 'HeapMemView') 'HeapMemView.exe'
$tests = Join-Path (Build-One (Join-Path $PSScriptRoot 'HeapMemViewTests.vcxproj') 'HeapMemViewTests') 'HeapMemViewTests.exe'
$work = Join-Path $Root 'hmv-integration'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
$sides = [ordered]@{ new = $tool }
if ($orig) { $sides.orig = $orig }
$counts = @{}
foreach ($k in $sides.Keys) {
    $d = Join-Path $work $k
    New-Item -ItemType Directory -Force $d | Out-Null
    $exe = Join-Path $d 'HeapMemView.exe'
    Copy-Item $sides[$k] $exe
    $r = Invoke-Quiet -Exe $tests -Arguments @('--drive', $exe) -Timeout 180
    $counts[$k] = if ($r.StdOut -match 'status=(\d+) Memory Blocks') { [int]$Matches[1] } else { -1 }
    if ($r.TimedOut -or $r.Dialogs.Count -or $r.Exit -ne 0) { Write-Host "FAIL HeapMemView drive $k exit $($r.Exit) timeout $($r.TimedOut) dialogs $($r.Dialogs -join ' | ') $($r.StdOut)"; $fail++ }
}
$ok = $counts.new -ge 16000 -and (-not $orig -or $counts.orig -eq $counts.new)
if (-not $ok) { $fail++ }
Write-Host ('{0} HeapMemView GUI scan of the helper: new {1}{2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $counts.new, $(if ($orig) { ", orig $($counts.orig)" } else { ', original not present' }))
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
exit [int]($fail -ne 0)
