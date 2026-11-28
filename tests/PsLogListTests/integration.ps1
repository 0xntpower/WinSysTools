# PsLogList end to end on synthetic records. Writes four invented records to the
# Application log under an unregistered source name (a standard user may do this,
# nothing gets registered, so nothing needs removing). Never clears a log.
#
#   - the rebuild prints each seeded record, in full, -s, -x and -s -x -t \t form
#   - with REWS_TARGETS set, the original prints the same bytes for the three
#     records it can read
#   - the fourth record carries %%1 with no parameter file and C0 controls. The
#     original dies on it with a heap corruption. The rebuild prints it with the
#     controls masked (S-L8) and exits 0
#   - -h with a span before 1601 shows every record (1A-L24)
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')

$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\PsLogList\PsLogList.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { Write-Host "FAIL PsLogList build: $($b.First)"; exit 1 }
$exe = Join-Path $b.OutDir 'PsLogList.exe'
$orig = if ($env:REWS_TARGETS) { Join-Path $env:REWS_TARGETS 'sysinternals\psloglist64.exe' } else { '' }

Add-Type -TypeDefinition @'
using System;
using System.Runtime.InteropServices;
public static class RewsPsLogSeed {
    [DllImport("advapi32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
    static extern IntPtr RegisterEventSourceA(string server, string source);
    [DllImport("advapi32.dll")]
    static extern bool DeregisterEventSource(IntPtr h);
    [DllImport("advapi32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
    static extern bool ReportEventA(IntPtr h, ushort type, ushort cat, uint id, byte[] sid, ushort n, uint dataLen, string[] strings, byte[] data);
    public static bool Write(string source, ushort type, uint id, byte[] sid, string[] strings, byte[] data) {
        IntPtr h = RegisterEventSourceA(null, source);
        if (h == IntPtr.Zero) return false;
        bool ok = ReportEventA(h, type, 0, id, sid, (ushort)(strings == null ? 0 : strings.Length), (uint)(data == null ? 0 : data.Length), strings, data);
        DeregisterEventSource(h);
        return ok;
    }
}
'@ -ErrorAction SilentlyContinue

$tag = "rews-pslogtest-$PID"
$system = New-Object System.Security.Principal.SecurityIdentifier('S-1-5-18')
$sid = New-Object byte[] $system.BinaryLength
$system.GetBinaryForm($sid, 0)
$seeded = @(
    [RewsPsLogSeed]::Write("$tag-1", 4, 1000, $sid, @('alpha', "beta with`ttab"), [byte[]](0..39 | ForEach-Object { $_ * 7 % 256 }))
    [RewsPsLogSeed]::Write("$tag-2", 2, 2001, $null, $null, $null)
    [RewsPsLogSeed]::Write("$tag-3", 8, 4003, $sid, @('line one', "line two`r`nline three`nlf"), $null)
    [RewsPsLogSeed]::Write("$tag-4", 1, 3002, $null, @('refers %%1 and %%2', "esc`u{1b}[31mred`u{7}"), [byte[]](65..90))
)
if ($seeded -contains $false) { Write-Host 'FAIL could not write the synthetic records'; exit 1 }

$work = Join-Path $Root "work\PsLogListTests-$PID"
New-Item -ItemType Directory -Force $work | Out-Null
$three = "$tag-1,$tag-2,$tag-3"
$cases = [ordered]@{
    full     = @('-nobanner', '-accepteula', '-o', $three, '-n', '3', 'Application')
    oneline  = @('-nobanner', '-accepteula', '-s', '-o', $three, '-n', '3', 'Application')
    extended = @('-nobanner', '-accepteula', '-x', '-o', $three, '-n', '3', 'Application')
    tabx     = @('-nobanner', '-accepteula', '-s', '-x', '-t', '\t', '-o', $three, '-n', '3', 'Application')
    typew    = @('-nobanner', '-accepteula', '-f', 'w', '-o', $three, '-n', '1', 'Application')
    exclude  = @('-nobanner', '-accepteula', '-e', '1000,3002,4003', '-o', "$tag*", '-n', '1', 'Application')
}
$failed = 0
function Verdict([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failed++ }
}

foreach ($k in $cases.Keys) {
    $mine = Join-Path $work "$k.rebuild.out"
    $r = Invoke-Quiet -Exe $exe -Arguments $cases[$k] -StdOutFile $mine -Timeout 120
    $text = [IO.File]::ReadAllText($mine, [Text.Encoding]::Latin1)
    Verdict ($r.Exit -eq 0 -and -not $r.TimedOut -and $r.Dialogs.Count -eq 0 -and $text.Contains($tag)) "PsLogList $k runs and shows the seeded records"
    if ($orig -and (Test-Path $orig)) {
        $theirs = Join-Path $work "$k.original.out"
        $o = Invoke-Quiet -Exe $orig -Arguments $cases[$k] -StdOutFile $theirs -Timeout 120
        $same = $o.Exit -eq $r.Exit -and ((Get-FileHash $mine).Hash -eq (Get-FileHash $theirs).Hash)
        Verdict $same "PsLogList $k matches the original byte for byte"
    }
}

# The hostile record: masked controls, the unresolved %%n kept as text, exit 0.
$hostile = Join-Path $work 'hostile.rebuild.out'
$r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', '-x', '-o', "$tag-4", '-n', '1', 'Application') -StdOutFile $hostile -Timeout 60
$text = [IO.File]::ReadAllText($hostile, [Text.Encoding]::Latin1)
Verdict ($r.Exit -eq 0 -and $text.Contains('refers %%1 and %%2') -and $text.Contains('esc.[31mred.') -and -not $text.Contains([char]0x1b)) 'PsLogList prints the hostile record with controls masked'

# A span reaching before 1601 keeps every record instead of none.
$r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', '-s', '-h', '99999999999', '-o', "$tag-2", '-n', '1', 'Application') -Timeout 60
Verdict ($r.Exit -eq 0 -and $r.StdOut.Contains("$tag-2")) 'PsLogList -h past 1601 keeps the record'

Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
if ($failed) { exit 1 }
exit 0
