# integration.ps1 -- AdInsight end to end, unelevated, through quietrun.
#
# 1. Impostor hook DLL (T-H3 for S-H4). A copy of the planted-DLL marker, padded
#    to exactly the size of the embedded hook DLL, is put at
#    %TEMP%\ADInsightDll.dll, the name AdInsight extracts to. "AdInsight -inject
#    999999" (no such process) must replace it with the embedded bytes, and the
#    marker must never fire. A file already at that name, or a loaded.marker
#    already in %TEMP%, makes the case skip rather than touch it.
# 2. ldaptest client half (T-L2). AdInsightTests --integration serves the pipe,
#    starts ldaptest (which talks only to localhost), injects the hook DLL built
#    for the same configuration, and checks the operation names and that the
#    synthetic bind password never reaches a record.
# Exit 0 when both pass or skip, 1 otherwise.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
. (Join-Path $PSScriptRoot 'HookResource.ps1')
$repo = $RewsRepoDir
$fail = 0

function Build([string]$proj) {
    $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { throw "$proj did not build: $($b.First)" }
    $b.OutDir
}

try {
    $appDir = Build (Join-Path $repo 'src\AdInsight\AdInsight.vcxproj')
    $dllDir = Get-RewsOutDir (Join-Path $repo 'src\AdInsight\AdInsightDll\AdInsightDll.vcxproj') 'Release' 'x64' $Root
    $ldapDir = Build (Join-Path $repo 'src\AdInsight\test\ldaptest.vcxproj')
    $testDir = Build (Join-Path $PSScriptRoot 'AdInsightTests.vcxproj')
    $markerDir = Build (Join-Path $repo 'tests\integration\DllPlant\Marker.vcxproj')
    $exe = Join-Path $appDir 'AdInsight.exe'
    $embedded = Get-HookResource $exe

    # ---- 1. impostor -------------------------------------------------------
    $target = Join-Path $env:TEMP 'ADInsightDll.dll'
    $markerOut = Join-Path $env:TEMP 'loaded.marker'
    if ((Test-Path $target) -or (Test-Path $markerOut)) {
        Write-Host "SKIP AdInsight impostor: $target or $markerOut already exists"
    }
    else {
        $marker = [IO.File]::ReadAllBytes((Join-Path $markerDir 'marker.dll'))
        if ($marker.Length -gt $embedded.Length) { throw 'marker.dll is larger than the hook DLL, cannot pad it' }
        $impostor = [byte[]]::new($embedded.Length)
        [Array]::Copy($marker, $impostor, $marker.Length)
        [IO.File]::WriteAllBytes($target, $impostor)
        try {
            $r = Invoke-Quiet -Exe $exe -Arguments @('-inject', '999999') -Timeout 60
            $now = [IO.File]::ReadAllBytes($target)
            $why = @()
            if ($r.TimedOut -or @($r.Dialogs).Count) { $why += "timeout $($r.TimedOut) dialogs [$($r.Dialogs -join ' | ')]" }
            if ($r.Exit -ne 3) { $why += "exit $($r.Exit), want 3 (no such process)" }
            if (-not [Linq.Enumerable]::SequenceEqual($now, $embedded)) { $why += 'the file does not hold the embedded bytes' }
            if (Test-Path $markerOut) { $why += "the impostor ran: $((Get-Content $markerOut -Raw -Encoding Unicode))" }
            if ($why.Count) { Write-Host "FAIL AdInsight impostor: $($why -join '; ')"; $fail++ }
            else { Write-Host "PASS AdInsight impostor: same-size impostor replaced by the $($embedded.Length) embedded bytes, marker never fired" }
        }
        finally {
            Remove-Item $target, $markerOut -Force -ErrorAction SilentlyContinue
        }
    }

    # ---- 2. ldaptest -------------------------------------------------------
    $dll = Join-Path $dllDir 'ADInsightDll.dll'
    $stage = Join-Path $env:TEMP "rews-adinsight-$PID"
    New-Item -ItemType Directory -Force $stage | Out-Null
    $staged = Join-Path $stage 'ADInsightDll.dll'
    Copy-Item $dll $staged
    try {
        $r = Invoke-Quiet -Exe (Join-Path $testDir 'AdInsightTests.exe') -Arguments @('--integration', (Join-Path $ldapDir 'ldaptest.exe'), $staged) -Timeout 120
        $ok = $r.Exit -eq 0 -and -not $r.TimedOut -and -not @($r.Dialogs).Count
        $summary = ($r.StdOut -split "`n" | Where-Object { $_ -match 'integration' }) -join ' / '
        if ($ok) { Write-Host "PASS AdInsight ldaptest: $summary" }
        else { Write-Host "FAIL AdInsight ldaptest: exit $($r.Exit) timeout $($r.TimedOut) dialogs [$($r.Dialogs -join ' | ')] $($r.StdOut)"; $fail++ }
    }
    finally {
        Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
    }
}
catch { Write-Host "FAIL AdInsight integration: $($_.Exception.Message)"; $fail++ }
exit [int]($fail -ne 0)
