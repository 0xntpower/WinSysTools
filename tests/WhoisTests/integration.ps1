# Whois against fake WHOIS servers on loopback (T-M6, S-M11, S-L8). Every reply
# is invented. Registry replies use upper-case domains, as the real ones do.
#
#   - a registry to registrar chain prints the same bytes as the original
#     (when REWS_TARGETS is set) and as recorded here
#   - an A to B to A referral loop ends after two queries (the original loops)
#   - a server that keeps asking to single out one record gets nine queries
#   - a server that never answers costs one receive timeout, then exit 0
#   - a 2 MiB reply is cut at 1 MiB
#   - C0 controls in a reply print as '.'
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
. (Join-Path $PSScriptRoot 'WhoisFake.ps1')

$repo = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$b = Invoke-RewsBuild -Project (Join-Path $repo 'src\Whois\Whois.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { Write-Host "FAIL Whois build: $($b.First)"; exit 1 }
$exe = Join-Path $b.OutDir 'Whois.exe'
$orig = if ($env:REWS_TARGETS) { Join-Path $env:REWS_TARGETS 'sysinternals\whois64.exe' } else { '' }
$haveOrig = $orig -and (Test-Path $orig)

$failed = 0
function Verdict([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "PASS $what" } else { Write-Host "FAIL $what"; $script:failed++ }
}
$work = Join-Path $Root "work\WhoisTests-$PID"
New-Item -ItemType Directory -Force $work | Out-Null
function Run([string]$program, [string[]]$arguments, [string]$name, [int]$timeout = 60) {
    $file = Join-Path $work "$name.out"
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $r = Invoke-Quiet -Exe $program -Arguments (@('-nobanner', '-accepteula') + $arguments) -StdOutFile $file -Timeout $timeout
    $sw.Stop()
    $r | Add-Member -NotePropertyName Bytes -NotePropertyValue ([IO.File]::ReadAllBytes($file)) -PassThru |
        Add-Member -NotePropertyName Seconds -NotePropertyValue $sw.Elapsed.TotalSeconds -PassThru
}
function Text($r) { [Text.Encoding]::Latin1.GetString($r.Bytes) }

[RewsWhoisFake]::StopAll()
try {
    [RewsWhoisFake]::Reply('127.0.0.1', "   Domain Name: EXAMPLE.COM`r`n   Registry Domain ID: 1234_DOMAIN_COM-VRSN`r`n   Registrar WHOIS Server: 127.0.0.2`r`n   Updated Date: 2026-01-01T00:00:00Z`r`n")
    [RewsWhoisFake]::Reply('127.0.0.2', "Domain Name: example.com`r`nRegistrar WHOIS Server: 127.0.0.2`r`nRegistrant Name: Invented Example`r`n")
    [RewsWhoisFake]::Stall('127.0.0.3')
    [RewsWhoisFake]::Flood('127.0.0.4', 2MB)
    [RewsWhoisFake]::Reply('127.0.0.5', "No match for `"NOSUCH.COM`".`r`n")
    [RewsWhoisFake]::Reply('127.0.0.6', "WHOIS Server: 127.0.0.7`r`n")
    [RewsWhoisFake]::Reply('127.0.0.7', "WHOIS Server: 127.0.0.6`r`n")
    [RewsWhoisFake]::Reply('127.0.0.8', "To single out one record, look it up with `"xxx`"`r`n")
    [RewsWhoisFake]::Reply('127.0.0.9', "Domain Name: EXAMPLE.COM`r`nWHOIS Server: 127.0.0.9`r`nescape `e[31mred`a bell`r`n")

    # What the original printed for this chain on 2026-11-22. The reply's own CRLF
    # becomes CR CR LF on text-mode stdout in both.
    $chain = "Connecting to 127.0.0.1...`r`n`r`nWHOIS Server: 127.0.0.2`r`r`n   Updated Date: 2026-01-01T00:00:00Z`r`r`n`r`n" +
        "Connecting to 127.0.0.2...`r`n`r`nWHOIS Server: 127.0.0.2`r`r`nRegistrant Name: Invented Example`r`r`n`r`n" +
        "`r`nDomain Name: example.com`r`r`nRegistrar WHOIS Server: 127.0.0.2`r`r`nRegistrant Name: Invented Example`r`r`n`r`n"
    $comparable = [ordered]@{
        chain   = @('example.com', '127.0.0.1')
        chainv  = @('-v', 'www.example.com', '127.0.0.1')
        nomatch = @('nosuch.com', '127.0.0.5')
        refused = @('example.com', '127.0.0.250')
    }
    foreach ($k in $comparable.Keys) {
        $r = Run $exe $comparable[$k] "$k.rebuild"
        Verdict ($r.Exit -eq 0 -and -not $r.TimedOut -and $r.Dialogs.Count -eq 0) "Whois $k runs"
        if ($k -eq 'chain') { Verdict ((Text $r) -ceq $chain) 'Whois chain prints the recorded bytes' }
        if ($haveOrig) {
            $o = Run $orig $comparable[$k] "$k.original"
            Verdict ($o.Exit -eq $r.Exit -and (Text $o) -ceq (Text $r) -and $o.StdErr -ceq $r.StdErr) "Whois $k matches the original"
        }
    }

    $r = Run $exe @('example.com', '127.0.0.6') 'loop' 30
    Verdict ($r.Exit -eq 0 -and -not $r.TimedOut -and [RewsWhoisFake]::Queries('127.0.0.6') -eq 1 -and [RewsWhoisFake]::Queries('127.0.0.7') -eq 1) 'Whois ends an A to B to A loop after two queries'

    $r = Run $exe @('example.com', '127.0.0.8') 'single' 30
    Verdict ($r.Exit -eq 0 -and -not $r.TimedOut -and [RewsWhoisFake]::Queries('127.0.0.8') -eq 9) 'Whois stops re-asking for one record after nine queries'

    $r = Run $exe @('example.com', '127.0.0.3') 'stall' 60
    Verdict ($r.Exit -eq 0 -and -not $r.TimedOut -and $r.Seconds -lt 30 -and $r.StdErr -match 'failed to respond') "Whois gives up on a silent server ($([int]$r.Seconds) s)"

    $r = Run $exe @('example.com', '127.0.0.4') 'flood' 60
    # 1 MiB of 64-byte lines holds 1MB * 63 / 64 letters, the next-server line adds a few.
    $kept = @($r.Bytes | Where-Object { $_ -eq 0x41 }).Count
    Verdict ($r.Exit -eq 0 -and -not $r.TimedOut -and [Math]::Abs($kept - 1MB * 63 / 64) -lt 128) "Whois keeps 1 MiB of a 2 MiB reply ($kept bytes of reply text)"

    $r = Run $exe @('example.com', '127.0.0.9') 'c0'
    $t = Text $r
    Verdict ($r.Exit -eq 0 -and $t.Contains('escape .[31mred. bell') -and -not $t.Contains([char]0x1b) -and -not $t.Contains([char]7)) 'Whois masks C0 controls in a reply'
}
finally {
    [RewsWhoisFake]::StopAll()
    Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
}
if ($failed) { exit 1 }
exit 0
