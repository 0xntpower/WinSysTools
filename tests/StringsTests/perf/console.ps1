# Strings output to a character device against output to a file (C-H1). The CRT
# leaves stdout unbuffered on a console and on NUL alike, so NUL stands in for
# the console without a window. The claim is that the device costs at most 3x the
# file. Input is invented: 4 MiB of short ASCII words between NUL bytes.
param([string]$Root = (Join-Path $env:TEMP 'rews-perf'))
$repo = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\Strings\Strings.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { throw "Strings did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'Strings.exe'
Assert-Release $exe

$work = Join-Path $env:TEMP "rews-perf-strings-$PID"
New-Item -ItemType Directory -Force $work | Out-Null
$inFile = Join-Path $work 'words.bin'
$rng = [Random]::new(5)
$bytes = [byte[]]::new(4MB)
for ($i = 0; $i -lt $bytes.Length; $i++) { $bytes[$i] = if ($rng.Next(9) -eq 0) { 0 } else { [byte](97 + $rng.Next(26)) } }
[IO.File]::WriteAllBytes($inFile, $bytes)
$toFile = Join-Path $work 'out.txt'
$cmd = Join-Path $env:SystemRoot 'System32\cmd.exe'
if ("$exe$inFile" -match '\s') { throw 'the probe passes paths to cmd unquoted, so they must hold no spaces' }
$run = { param($target) $r = Invoke-Quiet -Exe $cmd -Arguments @('/d', '/c', $exe, '-nobanner', '-accepteula', '-a', $inFile, '>', $target) -Timeout 300
    if ($r.Exit -ne 0 -or $r.TimedOut) { throw "Strings exited $($r.Exit) $($r.StdErr)" } }
$device = Measure-Median -Runs 3 { & $run 'NUL' }
$file = Measure-Median -Runs 3 { & $run $toFile }
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
[pscustomobject]@{ Metric = 'Strings.DeviceOverFile'; Value = [Math]::Round($device / [Math]::Max($file, 1), 2); Unit = 'ratio' }
