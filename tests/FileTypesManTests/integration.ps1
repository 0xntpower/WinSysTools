# FileTypesMan integration cases (S-M16, the export layouts, O-H3, Q-M18).
#
# The tool requires administrator rights, so this runs only with -Elevated: one
# launch of FileTypesManTests --batch through the elevated launcher, which runs
# every export of the rebuild (and of the original with REWS_TARGETS set) on a
# private desktop, then starts each GUI and measures it.
#
# A synthetic association is seeded under HKCU\Software\Classes first (.rewsg5
# and rewsg5.file, with a fullwidth <x-inj> in its MIME type and description and
# a quote and markup in the description) and removed afterwards. No real
# association is written.
#
# Checks: the .txt and .rewsg5 action exports and the .rewsg5 row of every types
# export are the same as the original's in all formats but Tabular, once the
# credit link is normalised. The markup formats are UTF-16 with a BOM and hold no
# raw <x-inj. The splitter bar is 4 pixels and the upper pane fills from the
# worker scan. Since F3b (2026-11-22) also: the whole types list in comma and
# Tabular form, a two-key sort and the .reg actions in Tabular are line for line
# the original's apart from the long MIME types, and with the config cleared the
# frame, toolbar, both panes and row count match the original and the toolbar
# band reads 240,240,240. Exit 0 on pass or skip, 1 on fail.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
if (-not $Elevated) { Write-Host 'SKIP FileTypesMan integration: needs -Elevated (the tool requires administrator rights)'; exit 0 }
$fail = 0
$targets = $env:REWS_TARGETS
$orig = if ($targets) { Join-Path $targets 'filetypesman-x64\FileTypesMan.exe' } else { '' }
if ($orig -and -not (Test-Path $orig)) { $orig = '' }

function Build-One([string]$proj, [string]$label) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL FileTypesMan integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}
$tool = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\FileTypesMan\FileTypesMan.vcxproj') 'FileTypesMan') 'FileTypesMan.exe'
$runner = Join-Path (Build-One (Join-Path $PSScriptRoot 'FileTypesManTests.vcxproj') 'FileTypesManTests') 'FileTypesManTests.exe'
$work = Join-Path $Root 'ftm-integration'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null

$seedKeys = 'HKCU:\Software\Classes\.rewsg5', 'HKCU:\Software\Classes\rewsg5.file'
foreach ($k in $seedKeys) { if (Test-Path $k) { Write-Host "SKIP FileTypesMan integration: $k exists"; exit 0 } }
if (Test-Path 'Registry::HKEY_CLASSES_ROOT\.rewsg5') { Write-Host 'SKIP FileTypesMan integration: HKCR .rewsg5 exists'; exit 0 }
$fw = [char]0xFF1C + 'x-inj' + [char]0xFF1E
$sides = [ordered]@{ new = $tool }
if ($orig) { $sides.orig = $orig }
$fmts = [ordered]@{ stext = 'txt'; stab = 'tab'; shtml = 'html'; sverhtml = 'vhtml'; sxml = 'xml'; scomma = 'csv' }
try {
    New-Item $seedKeys[0] -Force | Out-Null
    Set-ItemProperty $seedKeys[0] -Name '(default)' -Value 'rewsg5.file'
    Set-ItemProperty $seedKeys[0] -Name 'Content Type' -Value "text/x-rews$fw"
    Set-ItemProperty $seedKeys[0] -Name 'PerceivedType' -Value 'text'
    New-Item "$($seedKeys[1])\shell\open\command" -Force | Out-Null
    Set-ItemProperty $seedKeys[1] -Name '(default)' -Value "Rews G5 $fw & `"q`" <b>"
    Set-ItemProperty "$($seedKeys[1])\shell\open\command" -Name '(default)' -Value '"C:\rews-fixture\none.exe" "%1"'
    $lines = @()
    foreach ($k in $sides.Keys) {
        $d = Join-Path $work $k
        New-Item -ItemType Directory -Force $d | Out-Null
        $exe = Join-Path $d 'FileTypesMan.exe'
        Copy-Item $sides[$k] $exe
        foreach ($f in $fmts.Keys) {
            $x = $fmts[$f]
            $lines += "run|120|$d|`"$exe`" /$f `"$d\types.$x`""
            $lines += "run|120|$d|`"$exe`" /SelectedExt .txt /$f `"$d\act-txt.$x`""
            $lines += "run|120|$d|`"$exe`" /SelectedExt .rewsg5 /$f `"$d\act-g5.$x`""
        }
        $lines += "run|120|$d|`"$exe`" /stabular `"$d\types.tabular`""
        $lines += "run|120|$d|`"$exe`" /SelectedExt .reg /stabular `"$d\act-reg.tabular`""
        $lines += "run|120|$d|`"$exe`" /sort 11 /sort ~1 /scomma `"$d\types-sort.csv`""
        $lines += "measure|$exe|$d|20000"
        # A folder with no .cfg is the cleared config, the geometry the guide asks for.
        $g = Join-Path $work "$k-gui"
        New-Item -ItemType Directory -Force $g | Out-Null
        Copy-Item $sides[$k] (Join-Path $g 'FileTypesMan.exe')
        $lines += "measure|$(Join-Path $g 'FileTypesMan.exe')|$g|30000|-"
    }
    $list = Join-Path $work 'batch.txt'
    [IO.File]::WriteAllText($list, ($lines -join "`r`n"), [Text.UTF8Encoding]::new($false))
    $log = Join-Path $work 'batch.log'
    $r = Invoke-RewsElevated -Exe $runner -Arguments @('--batch', $list, $log) -WaitSec 1500
    if ($r.Error) { Write-Host "FAIL FileTypesMan integration: elevated batch: $($r.Error)"; exit 1 }
}
finally {
    foreach ($k in $seedKeys) { Remove-Item $k -Recurse -Force -ErrorAction SilentlyContinue }
}
$logText = Get-Content $log -ErrorAction SilentlyContinue
$bad = @($logText | Where-Object { $_ -match '^(timeout|start-failed|measure-no-window)' })
if ($bad.Count) { Write-Host "FAIL FileTypesMan batch: $($bad -join ' | ')"; $fail++ }

function Get-Text([string]$path) {
    if (-not (Test-Path $path)) { return $null }
    $b = [IO.File]::ReadAllBytes($path)
    if ($b.Length -ge 2 -and $b[0] -eq 0xFF -and $b[1] -eq 0xFE) { return [Text.Encoding]::Unicode.GetString($b, 2, $b.Length - 2) }
    return [Text.Encoding]::Default.GetString($b)
}
function Get-Norm([string]$t) { if ($null -eq $t) { return $null }; $t -replace 'https://github\.com/0xntpower/WinSysTools', 'LINK' -replace 'http://www\.nirsoft\.net/', 'LINK' }
# The .rewsg5 record of a types export, whatever the format.
function Get-SeedRecord([string]$t, [string]$x) {
    if ($null -eq $t) { return $null }
    switch ($x) {
        'xml' { $i = $t.IndexOf('<extension>.rewsg5<'); if ($i -lt 0) { return '' }; $s = $t.LastIndexOf('<item>', $i); $e = $t.IndexOf('</item>', $i); return $t.Substring($s, $e - $s) }
        'vhtml' { $i = $t.IndexOf('nowrap>.rewsg5'); if ($i -lt 0) { return '' }; $s = $t.LastIndexOf('<table', $i); $e = $t.IndexOf('</table>', $i); return $t.Substring($s, $e - $s) }
        'txt' { $i = $t.IndexOf(': .rewsg5'); if ($i -lt 0) { return '' }; $s = $t.LastIndexOf('=====', $i); $e = $t.IndexOf('=====', $i); return $t.Substring($s, $e - $s) }
        default { return (@($t -split "`r`n" | Where-Object { $_ -match '\.rewsg5' }) -join "`n") }
    }
}

foreach ($x in $fmts.Values) {
    $n = @{ types = Get-Text (Join-Path $work "new\types.$x"); txt = Get-Text (Join-Path $work "new\act-txt.$x"); g5 = Get-Text (Join-Path $work "new\act-g5.$x") }
    $why = @()
    if (-not $n.types -or -not (Get-SeedRecord $n.types $x)) { $why += 'no .rewsg5 row' }
    if ($x -in 'html', 'vhtml', 'xml') {
        foreach ($k in 'types', 'g5') { if ($n[$k] -and $n[$k].Contains('<x-inj')) { $why += "raw <x-inj in $k" } }
        $b = [IO.File]::ReadAllBytes((Join-Path $work "new\types.$x"))
        if ($b[0] -ne 0xFF -or $b[1] -ne 0xFE) { $why += 'no UTF-16 BOM' }
    }
    if ($orig) {
        $o = @{ types = Get-Text (Join-Path $work "orig\types.$x"); txt = Get-Text (Join-Path $work "orig\act-txt.$x"); g5 = Get-Text (Join-Path $work "orig\act-g5.$x") }
        if ((Get-Norm $o.txt) -cne (Get-Norm $n.txt)) { $why += '.txt actions differ' }
        if ((Get-Norm $o.g5) -cne (Get-Norm $n.g5)) { $why += '.rewsg5 actions differ' }
        if ((Get-SeedRecord $o.types $x) -cne (Get-SeedRecord $n.types $x)) { $why += '.rewsg5 row differs' }
        $ob = [IO.File]::ReadAllBytes((Join-Path $work "orig\act-txt.$x")); $nb = [IO.File]::ReadAllBytes((Join-Path $work "new\act-txt.$x"))
        if (($ob[0] -eq 0xFF) -ne ($nb[0] -eq 0xFF)) { $why += 'encoding differs' }
    }
    $ok = $why.Count -eq 0
    if (-not $ok) { $fail++ }
    Write-Host ('{0} FileTypesMan /s{1}: {2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $x, $(if ($ok) { $(if ($orig) { 'same as the original' } else { 'rebuild only' }) } else { $why -join ', ' }))
}

# The whole types list, every row against the original's (F3b). The one allowed
# difference is the MIME type the original leaves empty when it is longer than
# its 63-character field (deliberate deviation in the note). In Tabular that
# field is the fourth one, 20 characters from offset 63.
function Get-Lines([string]$path) { $t = Get-Text $path; if ($null -eq $t) { return @() }; @($t -split "`r`n") }
function Test-MimeOnly([string]$o, [string]$n, [string]$x) {
    if ($x -eq 'tabular') {
        if ($o.Length -ne $n.Length -or $o.Length -lt 84) { return $false }
        return $o.Substring(63, 20).Trim() -eq '' -and $o.Remove(63, 20) -ceq $n.Remove(63, 20)
    }
    foreach ($tok in ($n -split ',')) { if ($tok.Length -gt 63 -and ($n.Replace(",$tok,", ',,') -ceq $o)) { return $true } }
    return $false
}
if ($orig) {
    foreach ($f in 'types.csv', 'types.tabular', 'types-sort.csv', 'act-reg.tabular', 'act-txt.tab') {
        $x = [IO.Path]::GetExtension($f).TrimStart('.')
        $o = Get-Lines (Join-Path $work "orig\$f"); $n = Get-Lines (Join-Path $work "new\$f")
        $bad = 0; $mime = 0
        for ($i = 0; $i -lt [Math]::Max($o.Count, $n.Count); $i++) {
            if ($i -ge $o.Count -or $i -ge $n.Count) { $bad++; continue }
            if ($o[$i] -ceq $n[$i]) { continue }
            if (Test-MimeOnly $o[$i] $n[$i] $x) { $mime++ } else { $bad++ }
        }
        $ok = $o.Count -gt 1 -and $bad -eq 0
        if (-not $ok) { $fail++ }
        Write-Host ('{0} FileTypesMan {1}: {2} lines, {3} differ, {4} only by the long MIME type' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $f, $o.Count, $bad, $mime)
    }
}

# The GUI: the splitter bar, the rows, and with the config cleared the pane
# layout and toolbar against the original's, and the light toolbar band.
$m = @($logText | Where-Object { $_ -match '^measure ' })
$geo = @{}
foreach ($line in $m) {
    $v = @{}
    foreach ($kv in [regex]::Matches($line, '(\w+)=(-?[\d,]+)')) { $v[$kv.Groups[1].Value] = $kv.Groups[2].Value }
    $side = if ($line -match [regex]::Escape((Join-Path $work 'new'))) { 'new' } else { 'orig' }
    $cleared = $line -match '-gui\\FileTypesMan\.exe'
    $gap = [int]$v['gap']; $rows = [int]$v['rows']
    $ok = $gap -eq 4 -and ($side -ne 'new' -or $rows -gt 100)
    if ($side -eq 'new' -and $v['toolbarRGB'] -ne '240,240,240') { $ok = $false }
    if ($cleared) { $geo[$side] = $v }
    if (-not $ok) { $fail++ }
    Write-Host ('{0} FileTypesMan GUI {1}{2}: splitter bar {3} px, {4} rows, panes {5}/{6} px, toolbar {7} px {8}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $side, $(if ($cleared) { ' cleared config' } else { ' /nosaveload' }), $gap, $rows, $v['upperH'], $v['lowerH'], $v['toolbarH'], $v['toolbarRGB'])
}
if ($geo.orig -and $geo.new) {
    $why = @()
    foreach ($k in 'frameW', 'frameH', 'toolbarH', 'upperTop', 'upperH', 'lowerH', 'lowerBottom', 'rows') { if ($geo.orig[$k] -ne $geo.new[$k]) { $why += "$k $($geo.orig[$k]) against $($geo.new[$k])" } }
    if ($why.Count) { $fail++ }
    Write-Host ('{0} FileTypesMan GUI cleared config: {1}' -f ($(if ($why.Count) { 'FAIL' } else { 'PASS' })), $(if ($why.Count) { $why -join ', ' } else { 'frame, toolbar, both panes and rows the same as the original' }))
}
exit [int]($fail -ne 0)
