# Perf.ps1 -- helpers for the Release-only performance lane (T-H6). Dot-source it
# in a probe. run-perf.ps1 loads it for every probe it runs.
#
#   Assert-Release <exe>   throws unless the binary is a Release build. It needs
#                          the 0x800 Dependent Load Flag and the Control Flow
#                          Guard characteristic. Since O-M5 Debug carries the
#                          load flag too, so the flag alone no longer tells the
#                          two apart. CFG is Release-only (Debug keeps /ZI).
#   Measure-Median         runs a script block N times and returns the median
#                          wall time in milliseconds.
#
# A probe counts calls where the claim is structural (one handle snapshot per
# search) and times things only where the claim is about time.

function Assert-Release([string]$Exe) {
    $text = (& (Get-RewsDumpbin) /nologo /headers /loadconfig $Exe) -join "`n"
    $missing = @('0800 Dependent Load Flag', 'Control Flow Guard' | Where-Object { $text -notmatch [regex]::Escape($_) })
    if ($missing.Count) { throw "$Exe is not a Release build (missing $($missing -join ', ')), refusing to measure it" }
}

function Measure-Median([scriptblock]$Action, [int]$Runs = 5) {
    $times = @(1..$Runs | ForEach-Object {
            $sw = [Diagnostics.Stopwatch]::StartNew()
            & $Action | Out-Null
            $sw.Stop()
            $sw.Elapsed.TotalMilliseconds
        } | Sort-Object)
    return $times[[int][Math]::Floor($times.Count / 2)]
}
