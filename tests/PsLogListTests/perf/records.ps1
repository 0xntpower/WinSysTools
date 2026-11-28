# PsLogList time per record over the newest System log records in -s form (C-H2,
# C-M2, C-L1, C-L2). The SID and source caches are what this measures. The
# structural half (one lookup per distinct SID and per source in a dump) is
# checked by PsLogListTests. The output holds real log text, so it goes to a
# temp file that is deleted at once.
param([string]$Root = (Join-Path $env:TEMP 'rews-perf'))
$repo = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\PsLogList\PsLogList.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { throw "PsLogList did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'PsLogList.exe'
Assert-Release $exe

$records = 2000
$out = Join-Path $env:TEMP "rews-perf-psloglist-$PID.txt"
$ms = Measure-Median -Runs 3 {
    $r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', '-s', '-n', "$records", 'System') -StdOutFile $out -Timeout 300
    if ($r.Exit -ne 0 -or $r.TimedOut) { throw "PsLogList exited $($r.Exit)" }
}
$lines = @(Get-Content $out).Count
Remove-Item $out -ErrorAction SilentlyContinue
if ($lines -lt 100) { throw "only $lines System records to read, too few to time" }
[pscustomobject]@{ Metric = 'PsLogList.MicrosecondsPerRecord'; Value = [Math]::Round($ms * 1000 / $lines, 1); Unit = 'us' }
