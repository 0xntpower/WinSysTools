# pipe-squat.ps1 -- squats a helper pipe, runs a client against it and checks the
# impersonation level the client handed over (T-H3 for S-H5, T-M10 with -Reply).
#
#   pipe-squat.ps1 -Pipe pskllsvc -Tool PsKill -ToolArgs '\\.','999999'
#   pipe-squat.ps1 -Pipe getsidsv -Exe <path> -ToolArgs '\\.' -Reply 0000
#   pipe-squat.ps1 -SelfTest
#
# -Tool builds src\<Tool>\<Tool>.vcxproj (Release x64 unless -Platform says
# otherwise) and runs that, -Exe runs a given binary. squat.exe starts the
# client itself on quietrun's hidden desktop, so nothing races and nothing shows.
# -Expect Identification (default) passes when the client connected at
# identification level or lower. NoConnect passes when it never connected.
# -SelfTest checks the harness: a client with no SQOS flags must be caught, one
# with SECURITY_IDENTIFICATION must pass.
#
# PsShutdown is refused on this machine: if its client ever falls back to a local
# shutdown the box goes down. Run that case in the WinLab VM.
# Exit 0 on pass, 1 on fail.
param(
    [string]$Pipe = '',
    [string]$Tool = '',
    [string]$Exe = '',
    [string[]]$ToolArgs = @(),
    [string]$Platform = 'x64',
    [string]$Reply = '',
    [ValidateSet('Identification', 'NoConnect')][string]$Expect = 'Identification',
    [int]$Timeout = 30,
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\..\common\TestKit.ps1')

$b = Invoke-RewsBuild -Project (Join-Path $PSScriptRoot 'PipeSquat.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { Write-Host "FAIL pipe-squat: squat.exe did not build: $($b.First)"; exit 1 }
$squat = Join-Path $b.OutDir 'squat.exe'

function Invoke-Squat([string]$name, [string]$client, [string[]]$clientArgs, [string]$expect, [string]$label) {
    $sa = @('--timeout', "$(($Timeout - 5) * 1000)")
    if ($Reply) { $sa += @('--reply', $Reply) }
    $sa += @($name, '--', $client) + $clientArgs
    $r = Invoke-Quiet -Exe $squat -Arguments $sa -Timeout $Timeout
    $line = ($r.StdOut -split "`n" | Where-Object { $_ -like 'squat *' } | Select-Object -First 1)
    $why = @()
    if ($r.TimedOut) { $why += 'timeout' }
    if ($r.Dialogs.Count) { $why += "dialog [$($r.Dialogs -join ' | ')]" }
    switch ($r.Exit) {
        0 { if ($expect -ne 'Identification') { $why += 'client connected' } }
        1 { if ($expect -ne 'Impersonation') { $why += 'the client handed the squatter an impersonation token' } }
        3 { if ($expect -ne 'NoConnect') { $why += 'the client never connected' } }
        default { $why += "squat exit $($r.Exit)" }
    }
    $ok = $why.Count -eq 0
    Write-Host ('{0} pipe-squat {1}: {2} {3}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $label, $line, ($why -join ', ')).TrimEnd()
    return $ok
}

if ($SelfTest) {
    $n = "rews-squat-selftest-$PID"
    $a = Invoke-Squat $n $squat @('--client', $n, '0') 'Impersonation' 'self-test, no SQOS flags'
    $c = Invoke-Squat $n $squat @('--client', $n, '0x110000') 'Identification' 'self-test, SECURITY_IDENTIFICATION'
    exit [int](-not ($a -and $c))
}

if (-not $Pipe -or (-not $Tool -and -not $Exe)) { Write-Host 'FAIL pipe-squat: give -Pipe and -Tool or -Exe, or -SelfTest'; exit 1 }
if ($Tool) {
    $proj = Join-Path $RewsRepoDir "src\$Tool\$Tool.vcxproj"
    $tb = Invoke-RewsBuild -Project $proj -Configuration Release -Platform $Platform -Root $Root
    if (-not $tb.Ok) { Write-Host "FAIL pipe-squat: $Tool did not build: $($tb.First)"; exit 1 }
    $Exe = Join-Path $tb.OutDir "$Tool.exe"
}
if ((Split-Path $Exe -Leaf) -match '(?i)^psshutdown') {
    Write-Host 'FAIL pipe-squat: PsShutdown is not run on this machine, run its squatter case in the WinLab VM'
    exit 1
}
$ok = Invoke-Squat $Pipe $Exe $ToolArgs $Expect "$(Split-Path $Exe -Leaf) on $Pipe"
exit [int](-not $ok)
