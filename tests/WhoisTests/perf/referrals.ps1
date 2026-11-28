# Whois time to exit against a referral loop and a silent server (S-M11). The
# original never exits from either. Fake servers on loopback, invented replies.
param([string]$Root = (Join-Path $env:TEMP 'rews-perf'))
$repo = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
. (Join-Path $repo 'tests\WhoisTests\WhoisFake.ps1')
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\Whois\Whois.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { throw "Whois did not build: $($b.First)" }
$exe = Join-Path $b.OutDir 'Whois.exe'
Assert-Release $exe

[RewsWhoisFake]::StopAll()
try {
    [RewsWhoisFake]::Reply('127.0.0.6', "WHOIS Server: 127.0.0.7`r`n")
    [RewsWhoisFake]::Reply('127.0.0.7', "WHOIS Server: 127.0.0.6`r`n")
    [RewsWhoisFake]::Reply('127.0.0.8', "To single out one record, look it up with `"xxx`"`r`n")
    [RewsWhoisFake]::Stall('127.0.0.3')
    $time = {
        param($server)
        $sw = [Diagnostics.Stopwatch]::StartNew()
        $r = Invoke-Quiet -Exe $exe -Arguments @('-nobanner', '-accepteula', 'example.com', $server) -Timeout 90
        $sw.Stop()
        if ($r.TimedOut) { return 999 }
        [Math]::Round($sw.Elapsed.TotalSeconds, 1)
    }
    [pscustomobject]@{ Metric = 'Whois.LoopSeconds'; Value = (& $time '127.0.0.6'); Unit = 's' }
    [pscustomobject]@{ Metric = 'Whois.SingleOutSeconds'; Value = (& $time '127.0.0.8'); Unit = 's' }
    [pscustomobject]@{ Metric = 'Whois.StallSeconds'; Value = (& $time '127.0.0.3'); Unit = 's' }
}
finally {
    [RewsWhoisFake]::StopAll()
}
