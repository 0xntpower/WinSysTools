# SimpleProgramDebugger integration cases (N-M7, S-M5, Q-M16, the WOW64 address
# form). SimpleProgramDebuggerTests --drive starts the tool on quietrun's hidden
# desktop with /StartDebugProcess, waits for the session to end, reads every row
# of the list across processes and closes the tool.
#
# 1. The debuggee is a copy of SimpleProgramDebuggerTests in debuggee mode, a
#    Windows-subsystem exe, so it gets no console. The rows that do not depend on
#    timing or the machine (debug strings, the exception, the hid.dll load and
#    unload, the exit code) must be the same, in the same order, from
#    the original and the rebuild.
# 2. SysWOW64\rundll32.exe with no arguments, which exits at once: both list the
#    WOW64 breakpoint as an exception and print every address as 0x%8.8x.
# 3. A debuggee in a folder named "debug ee", started with no parameters, and a
#    debug.exe planted beside that folder. The original passes the path unquoted,
#    so CreateProcessW runs the planted debug.exe (exit 99). The rebuild quotes
#    it and runs the debuggee (exit 7). This is the S-M5 deviation.
#
# Without REWS_TARGETS only the rebuild runs. Exit 0 on pass, 1 on fail.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
$fail = 0
$targets = $env:REWS_TARGETS
$orig = if ($targets) { Join-Path $targets 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe' } else { '' }
if ($orig -and -not (Test-Path $orig)) { $orig = '' }

function Build-One([string]$proj, [string]$label) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL SimpleProgramDebugger integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}

$tool = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\SimpleProgramDebugger\SimpleProgramDebugger.vcxproj') 'SimpleProgramDebugger') 'SimpleProgramDebugger.exe'
$tests = Join-Path (Build-One (Join-Path $PSScriptRoot 'SimpleProgramDebuggerTests.vcxproj') 'SimpleProgramDebuggerTests') 'SimpleProgramDebuggerTests.exe'
$work = Join-Path $Root 'spd-integration'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$spaced = Join-Path $work 'debug ee'
New-Item -ItemType Directory -Force $spaced | Out-Null
$debuggee = Join-Path $spaced 'spd-debuggee.exe'
Copy-Item $tests $debuggee

$sides = [ordered]@{ new = $tool }
if ($orig) { $sides.orig = $orig }

function Invoke-Session([string]$side, [string]$name, [string]$path, [string]$params) {
    $d = Join-Path $work "$name-$side"
    New-Item -ItemType Directory -Force $d | Out-Null
    $exe = Join-Path $d 'SimpleProgramDebugger.exe'
    Copy-Item $sides[$side] $exe
    $a = @('--drive', $exe, '/StartDebugProcess', '/NewProcess.ProcessPath', $path)
    if ($params) { $a += @('/NewProcess.Params', $params) }
    $r = Invoke-Quiet -Exe $tests -Arguments $a -Timeout 120
    if ($r.TimedOut -or $r.Dialogs.Count -or $r.Exit -ne 0) { Write-Host "FAIL spd $name $side exit $($r.Exit) timeout $($r.TimedOut) dialogs $($r.Dialogs -join ' | ')"; $script:fail++ }
    $rows = @($r.StdOut -split "`n" | Where-Object { $_ -match "`t" } | ForEach-Object { , ($_.TrimEnd("`r") -split "`t") })
    if (-not $rows.Count) { Write-Host "FAIL spd $name $side read no rows: $(($r.StdOut -split "`n" | Select-Object -First 3) -join ' / ')"; $script:fail++ }
    return $rows
}

# Rows that hold for every run on every machine: type, file name, information.
# Unload Dll rows are left out: the original resolves their file name on the UI
# thread after the event, so a DLL freed with FreeLibrary shows an empty name or
# the name depending on timing, where the rebuild shows the name it cached at load.
# Repeats are dropped: OutputDebugString falls back through up to three paths when
# the debugger does not handle the event, and how many of them the original lists
# varies from run to run (two or three for a wide string here).
function Get-Stable($rows) {
    @(@($rows) | Where-Object { $_ } | Where-Object { $_[1] -in 'Debug String', 'Exception', 'Exit Process' -or ($_[1] -eq 'Load DLL' -and $_[4] -match '\\hid\.dll$') } |
        ForEach-Object { '{0}|{1}|{2}' -f $_[1], [IO.Path]::GetFileName($_[4]), $_[5] } | Select-Object -Unique)
}

$stable = @{}
foreach ($k in $sides.Keys) { $stable[$k] = Get-Stable (Invoke-Session $k 'debuggee' $debuggee '--debuggee') }
$ok = $stable.new -contains 'Exit Process||Exit Code: 0x00000007' -and $stable.new -contains 'Exception||Exception Code: 0xe0001234' -and
    @($stable.new | Where-Object { $_ -like 'Load DLL|hid.dll|*' }).Count -eq 1
# The original resolves a Load DLL file name on its UI thread after the event, so
# for hid.dll, which the debuggee frees at once, it sometimes shows no name and the
# row drops out here. So the original's rows must appear in the rebuild's, in order.
function Test-InOrder($sub, $all) { $i = 0; foreach ($x in $all) { if ($i -lt $sub.Count -and $sub[$i] -eq $x) { $i++ } }; return $i -eq $sub.Count }
if ($orig) { $ok = $ok -and $stable.orig.Count -ge 4 -and (Test-InOrder @($stable.orig) @($stable.new)) }
if (-not $ok) { $fail++; Write-Host "  new:  $($stable.new -join ' / ')"; if ($orig) { Write-Host "  orig: $($stable.orig -join ' / ')" } }
Write-Host ('{0} spd debuggee: new {1} stable rows{2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $stable.new.Count, $(if ($orig) { ", orig $($stable.orig.Count), all in the rebuild's in order" } else { '' }))

$wow = @{}
foreach ($k in $sides.Keys) { $wow[$k] = Invoke-Session $k 'wow64' 'C:\Windows\SysWOW64\rundll32.exe' '' }
foreach ($k in $wow.Keys) {
    $addr = @($wow[$k] | ForEach-Object { $_[3] } | Where-Object { $_ })
    $short = $addr.Count -gt 0 -and @($addr | Where-Object { $_ -notmatch '^0x[0-9a-f]{8}$' }).Count -eq 0
    $bp = @($wow[$k] | Where-Object { $_[1] -eq 'Exception' -and $_[5] -eq 'Exception Code: 0x4000001f, Parameters: , 0x00000000' }).Count -eq 1
    $ok = $short -and $bp
    if (-not $ok) { $fail++ }
    Write-Host ('{0} spd wow64 {1}: {2} addresses, all 0x%8.8x {3}, breakpoint row {4}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $k, $addr.Count, $short, $bp)
}

# No parameters, a space in the folder and a planted debug.exe (S-M5).
Copy-Item $tests (Join-Path $work 'debug.exe')
foreach ($k in $sides.Keys) {
    $exit = @(Get-Stable (Invoke-Session $k 'spaced' $debuggee '') | Where-Object { $_ -like 'Exit Process||*' })
    $want = if ($k -eq 'new') { 'Exit Process||Exit Code: 0x00000007' } else { 'Exit Process||Exit Code: 0x00000063' }
    $ok = $exit.Count -eq 1 -and $exit[0] -eq $want
    if (-not $ok) { $fail++ }
    Write-Host ('{0} spd spaced path, no parameters, {1}: {2}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $k, ($exit -join ' / '))
}

Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
exit [int]($fail -ne 0)
