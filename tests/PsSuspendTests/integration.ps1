# PsSuspend integration cases (T-H3, T-M10).
#
# Helper-pipe squatter on \\.\pipe\psspndsvc. `pssuspend \\. 999999` takes the
# remote path, so it talks to squat.exe and never suspends anything. Each case
# checks the client handed out Identification only and how it exited on the
# squatter's reply: none, two bytes, a whole packet with status 87, and a whole
# packet with status 0 (the one reply a client cannot tell from a real helper).
#
# Exit 0 on pass, 1 on fail.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
$fail = 0

function Build-One([string]$proj, [string]$label) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL PsSuspend integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}

$squat = Join-Path (Build-One (Join-Path $PSScriptRoot '..\integration\PipeSquat\PipeSquat.vcxproj') 'squat.exe') 'squat.exe'
$tool = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\PsSuspend\PsSuspend.vcxproj') 'PsSuspend') 'PsSuspend.exe'

# A whole 0x114-byte answer: status at 0x10C, count at 0x110, little endian.
function Hex32([uint32]$v) { -join ([BitConverter]::GetBytes($v) | ForEach-Object { $_.ToString('x2') }) }
function Packet([uint32]$status, [uint32]$count) { ('00' * 0x10C) + (Hex32 $status) + (Hex32 $count) }

$cases = @(
    @{ Name = 'no reply'; Reply = ''; Ok = $false }
    @{ Name = 'two bytes'; Reply = '0000'; Ok = $false }
    @{ Name = 'status 87'; Reply = (Packet 87 0); Ok = $false }
    @{ Name = 'status 0'; Reply = (Packet 0 1); Ok = $true }
)
foreach ($c in $cases) {
    $sa = @('--timeout', '20000')
    if ($c.Reply) { $sa += @('--reply', $c.Reply) }
    $sa += @('psspndsvc', '--', $tool, '-accepteula', '-nobanner', '\\.', '999999')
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
    Write-Host ('{0} PsSuspend squat {1}: {2} {3}' -f $(if ($why.Count) { 'FAIL' } else { 'PASS' }), $c.Name, $line, ($why -join ', ')).TrimEnd()
}

exit [int]($fail -ne 0)
