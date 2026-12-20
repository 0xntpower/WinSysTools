# ProcDump -e against a throwaway faulting process this script starts (S-L25).
# The target is ProcDumpTests.exe --fault, run through quietrun so its crash
# raises no box. The dump must carry the faulting thread's context in its
# exception stream, and the dump file gets the protected DACL (S-M21). Every dump
# is deleted afterwards.
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')

$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\ProcDump\ProcDump.vcxproj') -Configuration Release -Platform x64 -Root $Root
$t = Invoke-RewsBuild -Project (Join-Path $PSScriptRoot 'ProcDumpTests.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok -or -not $t.Ok) { Write-Host "FAIL build: $($b.First) $($t.First)"; exit 1 }
$exe = Join-Path $b.OutDir 'ProcDump.exe'
$target = Join-Path $t.OutDir 'ProcDumpTests.exe'
$quiet = Get-RewsQuietRun -Root $Root

$failed = 0
function Verdict([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failed++ }
}

# The ThreadContext size in a minidump's exception stream, or -1.
function ExceptionContextSize([string]$path) {
    $bytes = [IO.File]::ReadAllBytes($path)
    if ([Text.Encoding]::ASCII.GetString($bytes, 0, 4) -ne 'MDMP') { return -1 }
    $count = [BitConverter]::ToUInt32($bytes, 8)
    $dir = [BitConverter]::ToUInt32($bytes, 12)
    for ($i = 0; $i -lt $count; $i++) {
        $entry = $dir + 12 * $i
        if ([BitConverter]::ToUInt32($bytes, $entry) -eq 6) {
            $rva = [BitConverter]::ToUInt32($bytes, $entry + 8)
            return [BitConverter]::ToUInt32($bytes, $rva + 8 + 152)
        }
    }
    return -1
}

$work = Join-Path $Root "work\ProcDumpTests-$PID"
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
try {
    $pidFile = Join-Path $work 'target.pid'
    $si = New-Object System.Diagnostics.ProcessStartInfo
    $si.FileName = $quiet
    foreach ($a in @('run', '--timeout', '60', '--', $target, '--fault', $pidFile)) { $si.ArgumentList.Add($a) }
    $si.UseShellExecute = $false
    $si.CreateNoWindow = $true
    $si.RedirectStandardOutput = $true
    $si.RedirectStandardError = $true
    $runner = [System.Diagnostics.Process]::Start($si)
    for ($i = 0; $i -lt 50 -and -not (Test-Path $pidFile); $i++) { Start-Sleep -Milliseconds 100 }
    $targetPid = (Get-Content $pidFile -Raw).Trim()
    $r = Invoke-Quiet -Exe $exe -Arguments @('-accepteula', '-nobanner', '-e', '-mm', $targetPid, $work) -Timeout 60
    $runner.WaitForExit(60000) | Out-Null
    $dump = @(Get-ChildItem $work -Filter *.dmp)
    $once = $r.Exit -eq 1 -and $dump.Count -eq 1 -and $r.StdOut -match 'Exception: C0000005\.ACCESS_VIOLATION'
    Verdict $once 'ProcDump -e dumps the faulting process once'
    if (-not $once) { Write-Host ('  exit 0x{0:X}, {1} dump(s), stdout:' -f $r.Exit, $dump.Count); $r.StdOut -split "`r?`n" | Where-Object { $_ } | ForEach-Object { Write-Host "    $_" } }
    if ($dump.Count -eq 1) {
        $size = ExceptionContextSize $dump[0].FullName
        Verdict ($size -gt 0) "ProcDump -e writes the thread context into the exception stream ($size bytes, file $($dump[0].Length) bytes)"
        # Rendered by the same converter as the file's, so an account whose SID has
        # an SDDL alias (LA, the built-in administrator) still compares.
        $me = [Security.Principal.WindowsIdentity]::GetCurrent().User.Value
        $want = ([Security.AccessControl.RawSecurityDescriptor]::new("D:P(A;;FA;;;SY)(A;;FA;;;BA)(A;;FA;;;$me)")).GetSddlForm('Access')
        $got = (Get-Acl $dump[0].FullName).GetSecurityDescriptorSddlForm('Access')
        Verdict ($got -eq $want) 'ProcDump dump carries the protected DACL'
        if ($got -ne $want) { Write-Host "  got $got, want $want" }
    }
}
finally {
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}
if ($failed) { exit 1 }
exit 0
