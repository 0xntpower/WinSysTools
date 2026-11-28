# iconsext integration cases (T-H1 well-formed half, N-H3).
#
# 1. /save of every icon of shell32 and every cursor of comctl32 (as .cur and
#    as .ico). With REWS_TARGETS set the original saves the same and every file
#    must match by name and SHA-256. Without it the rebuild must save at least
#    one file per case.
# 2. The GUI scan on the worker: iconsextTests --gui-scan starts the tool with
#    -scanpath shell32.dll on the hidden desktop, presses OK in the Search
#    dialog and reads "N item(s)" once the scan is over. With REWS_TARGETS set
#    the original's count must be the same.
#
# imageres.dll is left out on purpose: two of its group names hold < and >,
# which the original cannot save and the rebuild saves with _ (S-L16, recorded
# in analysis\iconsext.md). Exit 0 on pass, 1 on fail.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
$fail = 0
$targets = $env:REWS_TARGETS
$orig = if ($targets) { Join-Path $targets 'iconsext\iconsext.unpacked.exe' } else { '' }
if ($orig -and -not (Test-Path $orig)) { $orig = '' }

function Build-One([string]$proj, [string]$label) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform Win32 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL iconsext integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}

$tool = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\iconsext\iconsext.vcxproj') 'iconsext') 'iconsext.exe'
$tests = Join-Path (Build-One (Join-Path $PSScriptRoot 'iconsextTests.vcxproj') 'iconsextTests') 'iconsextTests.exe'
$work = Join-Path $Root 'iconsext-integration'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null

# Each side runs from its own copy, so neither reads or writes a config elsewhere.
$sides = [ordered]@{ new = $tool }
if ($orig) { $sides.orig = $orig }
$copies = @{}
foreach ($k in $sides.Keys) {
    $d = Join-Path $work "bin-$k"
    New-Item -ItemType Directory -Force $d | Out-Null
    $copies[$k] = Join-Path $d 'iconsext.exe'
    Copy-Item $sides[$k] $copies[$k]
}

function Get-Listing([string]$dir) {
    @(Get-ChildItem $dir -File | Sort-Object Name | ForEach-Object { '{0} {1}' -f $_.Name, (Get-FileHash $_.FullName -Algorithm SHA256).Hash })
}

$cases = @(
    @{ Name = 'shell32-icons'; Args = @('C:\Windows\System32\shell32.dll', '-icons') }
    @{ Name = 'comctl32-cur'; Args = @('C:\Windows\System32\comctl32.dll', '-cursors') }
    @{ Name = 'comctl32-asico'; Args = @('C:\Windows\System32\comctl32.dll', '-cursors', '-asico') }
)
foreach ($c in $cases) {
    $lists = @{}
    foreach ($k in $copies.Keys) {
        $out = Join-Path $work "$($c.Name)-$k"
        New-Item -ItemType Directory -Force $out | Out-Null
        $r = Invoke-Quiet -Exe $copies[$k] -Arguments (@('/save', $c.Args[0], $out) + $c.Args[1..($c.Args.Count - 1)]) -Timeout 120
        if ($r.TimedOut -or $r.Dialogs.Count -or $r.Exit -ne 0) { Write-Host "FAIL iconsext $($c.Name) $k exit $($r.Exit) timeout $($r.TimedOut) dialogs $($r.Dialogs -join ' | ')"; $fail++ }
        $lists[$k] = Get-Listing $out
    }
    $ok = $lists.new.Count -gt 0
    $why = "new $($lists.new.Count) files"
    if ($orig) {
        $diff = @(Compare-Object $lists.orig $lists.new)
        $ok = $ok -and $diff.Count -eq 0
        $why += ", orig $($lists.orig.Count) files, $($diff.Count) differ"
    }
    if (-not $ok) { $fail++ }
    Write-Host ('{0} iconsext save {1}: {2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $c.Name, $why)
}

$counts = @{}
foreach ($k in $copies.Keys) {
    $r = Invoke-Quiet -Exe $tests -Arguments @('--gui-scan', $copies[$k], 'C:\Windows\System32\shell32.dll') -Timeout 180
    $counts[$k] = if ($r.StdOut -match 'items=(-?\d+)') { [int]$Matches[1] } else { -1 }
    if ($r.TimedOut -or $r.Dialogs.Count -or $r.Exit -ne 0) { Write-Host "FAIL iconsext gui-scan $k exit $($r.Exit) timeout $($r.TimedOut) dialogs $($r.Dialogs -join ' | ')"; $fail++ }
}
$ok = $counts.new -gt 0 -and (-not $orig -or $counts.orig -eq $counts.new)
if (-not $ok) { $fail++ }
Write-Host ('{0} iconsext gui-scan shell32: new {1} items{2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $counts.new, $(if ($orig) { ", orig $($counts.orig) items" } else { ', original not present' }))

Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
exit [int]($fail -ne 0)
