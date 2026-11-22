# PsKill integration cases (T-H3, T-M10, S-L35 at the command line).
#
# 1. Helper-pipe squatter on \\.\pipe\pskllsvc. `pskill \\. 999999` takes the
#    remote path, so it talks to squat.exe and never kills anything. Each case
#    checks the client handed out Identification only and how it exited on the
#    squatter's reply: none, two bytes, a whole packet with status 87, and a
#    whole packet with status 0 (the one reply a client cannot tell from a real
#    helper).
# 2. --cli-kill from PsKillTests: the rebuild kills a child of the test by PID,
#    and a child with its own child with -t. With REWS_TARGETS set the original
#    does the same and the two outputs must match.
#
# Every process killed here is one the test started. Exit 0 on pass, 1 on fail.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
$fail = 0

function Build-One([string]$proj, [string]$label) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL PsKill integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}

$squat = Join-Path (Build-One (Join-Path $PSScriptRoot '..\integration\PipeSquat\PipeSquat.vcxproj') 'squat.exe') 'squat.exe'
$pskill = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\PsKill\PsKill.vcxproj') 'PsKill') 'PsKill.exe'
$tests = Join-Path (Build-One (Join-Path $PSScriptRoot 'PsKillTests.vcxproj') 'PsKillTests') 'PsKillTests.exe'

# A whole 0x118-byte answer: status at 0x110, count at 0x114, little endian.
function Hex32([uint32]$v) { -join ([BitConverter]::GetBytes($v) | ForEach-Object { $_.ToString('x2') }) }
function Packet([uint32]$status, [uint32]$count) { ('00' * 0x110) + (Hex32 $status) + (Hex32 $count) }

$cases = @(
    @{ Name = 'no reply'; Reply = ''; Ok = $false }
    @{ Name = 'two bytes'; Reply = '0000'; Ok = $false }
    @{ Name = 'status 87'; Reply = (Packet 87 0); Ok = $false }
    @{ Name = 'status 0'; Reply = (Packet 0 1); Ok = $true }
)
foreach ($c in $cases) {
    $sa = @('--timeout', '20000')
    if ($c.Reply) { $sa += @('--reply', $c.Reply) }
    $sa += @('pskllsvc', '--', $pskill, '-accepteula', '-nobanner', '\\.', '999999')
    $r = Invoke-Quiet -Exe $squat -Arguments $sa -Timeout 30
    $line = ($r.StdOut -split "`n" | Where-Object { $_ -like 'squat *' } | Select-Object -First 1)
    $why = @()
    if ($r.TimedOut) { $why += 'timeout' }
    if ($r.Dialogs.Count) { $why += "dialog [$($r.Dialogs -join ' | ')]" }
    if ($r.Exit -ne 0) { $why += "squat exit $($r.Exit) (1 means an impersonation token was handed out)" }
    if ($line -notmatch 'client-exit=(\S+)') { $why += 'no client exit' }
    else {
        $exit = $Matches[1]
        if ($c.Ok -and $exit -ne '0') { $why += "client exit $exit, expected 0" }
        if (-not $c.Ok -and ($exit -eq '0' -or $exit -eq 'timeout')) { $why += "client exit $exit, expected a failure" }
    }
    if ($why.Count) { $fail++ }
    Write-Host ('{0} PsKill squat {1}: {2} {3}' -f $(if ($why.Count) { 'FAIL' } else { 'PASS' }), $c.Name, $line, ($why -join ', ')).TrimEnd()
}

function CliKill([string]$exe, [string[]]$extra) {
    $r = Invoke-Quiet -Exe $tests -Arguments (@('--cli-kill', $exe) + $extra) -Timeout 60
    if ($r.TimedOut -or $r.Dialogs.Count -or $r.Exit -ne 0) { return "driver failed: exit $($r.Exit) $($r.Dialogs -join ' | ')" }
    return $r.StdOut
}

foreach ($mode in @(@{ Name = 'by pid'; Args = @(); Expect = 'Process <pid> killed.' }, @{ Name = 'tree'; Args = @('-t'); Expect = 'descended from and including <pid> killed.' })) {
    $mine = CliKill $pskill $mode.Args
    $ok = $mine -match 'exit=0' -and $mine -match [regex]::Escape($mode.Expect) -and $mine -match 'root-alive=0 grandchild-alive=0'
    $note = ''
    if ($ok -and $env:REWS_TARGETS) {
        $orig = Join-Path $env:REWS_TARGETS 'sysinternals\pskill64.exe'
        if (Test-Path $orig) {
            $theirs = CliKill $orig $mode.Args
            if ($theirs -ne $mine) { $ok = $false; $note = "differs from the original: [$theirs] against [$mine]" } else { $note = 'same as the original' }
        }
    }
    if (-not $ok) { $fail++; if (-not $note) { $note = "[$mine]" } }
    Write-Host ('{0} PsKill cli {1}: {2}' -f $(if ($ok) { 'PASS' } else { 'FAIL' }), $mode.Name, $note).TrimEnd()
}

exit [int]($fail -ne 0)
