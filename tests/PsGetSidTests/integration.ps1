# PsGetSid integration cases (T-H3, T-M10).
#
# Helper-pipe squatter on \\.\pipe\getsidsv. `psgetsid \\.` takes the remote
# machine-SID path, so it talks to squat.exe. Each case checks the client handed
# out Identification only and how it exited on the squatter's reply: none, two
# bytes, a whole packet with status 5, and a whole packet with status 0 and no
# terminator, where the client must print exactly the 256 text bytes and nothing
# beyond them.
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
    if (-not $b.Ok) { Write-Host "FAIL PsGetSid integration: $label did not build: $($b.First)"; exit 1 }
    return $b.OutDir
}

$squat = Join-Path (Build-One (Join-Path $PSScriptRoot '..\integration\PipeSquat\PipeSquat.vcxproj') 'squat.exe') 'squat.exe'
$tool = Join-Path (Build-One (Join-Path $RewsRepoDir 'src\PsGetSid\PsGetSid.vcxproj') 'PsGetSid') 'PsGetSid.exe'

function Hex32([uint32]$v) { -join ([BitConverter]::GetBytes($v) | ForEach-Object { $_.ToString('x2') }) }

$cases = @(
    @{ Name = 'no reply'; Reply = ''; Ok = $false }
    @{ Name = 'two bytes'; Reply = '0000'; Ok = $false }
    @{ Name = 'status 5'; Reply = (Hex32 5) + ('00' * 0x100); Ok = $false }
    @{ Name = 'unterminated'; Reply = (Hex32 0) + ('41' * 0x100); Ok = $true; Text = ('A' * 0x100) }
)
foreach ($c in $cases) {
    $sa = @('--timeout', '20000')
    if ($c.Reply) { $sa += @('--reply', $c.Reply) }
    $sa += @('getsidsv', '--', $tool, '-accepteula', '-nobanner', '\\.')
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
    if ($c.Text) {
        $runs = [regex]::Matches($r.StdOut, 'A+') | ForEach-Object { $_.Length }
        if (@($runs).Count -ne 1 -or $runs[0] -ne $c.Text.Length) { $why += "printed A runs [$($runs -join ',')], expected one of $($c.Text.Length)" }
    }
    if ($why.Count) { $fail++ }
    Write-Host ('{0} PsGetSid squat {1}: {2} {3}' -f $(if ($why.Count) { 'FAIL' } else { 'PASS' }), $c.Name, $line, ($why -join ', ')).TrimEnd()
}

exit [int]($fail -ne 0)
