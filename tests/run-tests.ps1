# run-tests.ps1 -- builds and runs every test project, then the shipped /selftest
# smoke checks and every per-tool integration script.
#
#   test projects   every tests\<Name>Tests\<Name>Tests.vcxproj, found by folder,
#                   so adding a project never edits a shared file. Each
#                   configuration the project declares is built, and the exe of
#                   each one except Analyze runs through quietrun.
#   smoke           /selftest of the Release builds of VNCPassView, rdpv,
#                   CredentialsFileView and ProductKeyScanner (T-M1). The test
#                   projects are the source of truth, this only checks that the
#                   shipped binaries still pass their own vectors.
#   elevated lane   /selftest of smsniff and SniffPass, which carry
#                   requireAdministrator. Skipped unless -Elevated is given.
#                   Runs through the elevated launcher under its lock.
#   integration     every tests\<Name>Tests\integration.ps1, called in process
#                   with -Root and -Elevated. It must end with "exit 0" or
#                   "exit 1".
#
# Fails (exit 1) on any build error or warning in a test project, any failed
# check, non-zero exit, dialog or timeout. Outputs go under -Root, never into
# the tree.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [string[]]$Only = @(),
    [string[]]$Configs = @(),
    [int]$Timeout = 300,
    [int]$Throttle = 4,
    [switch]$Elevated,
    [switch]$NoSmoke,
    [switch]$NoIntegration
)
$ErrorActionPreference = 'Stop'
$kit = Join-Path $PSScriptRoot 'common\TestKit.ps1'
. $kit
$started = Get-Date
$fails = [Collections.Generic.List[string]]::new()
$passes = 0

function Write-Verdict([bool]$ok, [string]$what, [string]$detail = '') {
    if ($ok) { $script:passes++; Write-Host "PASS $what $detail" }
    else { $script:fails.Add("$what $detail"); Write-Host "FAIL $what $detail" }
}

function Test-QuietResult($r, [string]$what) {
    $problems = @()
    if (-not $r.Started) { $problems += 'did not start' }
    if ($r.TimedOut) { $problems += 'timeout' }
    if ($r.Dialogs.Count) { $problems += ($r.Dialogs | ForEach-Object { "dialog [$_]" }) }
    if ($r.Exit -ne 0) { $problems += ('exit 0x{0:X}' -f $r.Exit) }
    Write-Verdict ($problems.Count -eq 0) $what ($problems -join ', ')
}

$q = Get-RewsQuietRun -Root $Root
$global:RewsQuietRunExe = $q

# ---- test projects --------------------------------------------------------
$projects = @(Get-ChildItem $PSScriptRoot -Directory -Filter '*Tests' | ForEach-Object {
        Get-ChildItem $_.FullName -Filter "$($_.Name).vcxproj" -File
    } | Where-Object { -not $Only.Count -or $Only -contains $_.BaseName })
Write-Host "test projects: $(@($projects | ForEach-Object BaseName) -join ', ')"

$builds = $projects | ForEach-Object -ThrottleLimit $Throttle -Parallel {
    . $using:kit
    $p = $_
    $want = @($using:Configs)
    foreach ($c in Get-RewsProjectConfigs $p.FullName) {
        if ($want.Count -and $want -notcontains $c) { continue }
        $conf, $plat = $c -split '\|'
        $b = Invoke-RewsBuild -Project $p.FullName -Configuration $conf -Platform $plat -Root $using:Root
        [pscustomobject]@{ Name = $p.BaseName; Conf = $conf; Plat = $plat; Build = $b }
    }
} | Sort-Object Name, Plat, Conf

foreach ($b in $builds) {
    $tag = "$($b.Name) $($b.Conf)|$($b.Plat)"
    $ok = $b.Build.Ok -and $b.Build.Warnings -eq 0
    if (-not $ok) { Write-Verdict $false "build $tag" "$($b.Build.First) (log $($b.Build.Log))"; continue }
    if ($b.Conf -eq 'Analyze') { Write-Verdict $true "build $tag" '(analyze, build only)'; continue }
    $exe = Join-Path $b.Build.OutDir "$($b.Name).exe"
    $r = Invoke-Quiet -Exe $exe -Timeout $Timeout
    if ($r.StdOut) { $r.StdOut -split "`n" | Where-Object { $_ -match '^(FAIL|  note)' } | ForEach-Object { Write-Host "    $_" } }
    Test-QuietResult $r "run $tag"
}

# ---- shipped self-tests -----------------------------------------------------
if ($Only.Count -or $NoSmoke) { Write-Host 'SKIP smoke: -Only or -NoSmoke given' }
else {
    foreach ($tool in 'VNCPassView', 'rdpv', 'CredentialsFileView', 'ProductKeyScanner') {
        $proj = Join-Path $RewsRepoDir "src\$tool\$tool.vcxproj"
        foreach ($c in Get-RewsProjectConfigs $proj | Where-Object { $_ -like 'Release|*' }) {
            $plat = ($c -split '\|')[1]
            $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform $plat -Root $Root
            if (-not $b.Ok) { Write-Verdict $false "smoke $tool $plat" "build: $($b.First)"; continue }
            $r = Invoke-Quiet -Exe (Join-Path $b.OutDir "$tool.exe") -Arguments @('/selftest') -Timeout 60
            Test-QuietResult $r "smoke $tool Release|$plat /selftest"
        }
    }
}

# ---- elevated lane ------------------------------------------------------------
if ($Only.Count -or $NoSmoke) { }
elseif (-not $Elevated) { Write-Host 'SKIP elevated lane: smsniff and SniffPass /selftest need -Elevated (runs through the elevated launcher)' }
else {
    $stage = Join-Path $PSScriptRoot 'out\elevated'
    Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $stage | Out-Null
    $lane = @(
        @{ Tool = 'smsniff'; Args = @('/selftest', (Join-Path $stage 'smsniff-selftest.txt')); Report = 'smsniff-selftest.txt'; Pass = 'RESULT: PASS' }
        @{ Tool = 'SniffPass'; Args = @('/selftest', "$stage\"); Report = 'sp_selftest.txt'; Pass = 'parser: ALL PASS' }
    )
    foreach ($t in $lane) {
        $proj = Join-Path $RewsRepoDir "src\$($t.Tool)\$($t.Tool).vcxproj"
        $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
        if (-not $b.Ok) { Write-Verdict $false "elevated $($t.Tool)" "build: $($b.First)"; continue }
        $exe = Join-Path $stage "$($t.Tool).exe"
        Copy-Item (Join-Path $b.OutDir "$($t.Tool).exe") $exe -Force
        $e = Invoke-RewsElevated -Exe $exe -Arguments $t.Args -WorkDir $stage -WaitSec 60
        $report = Join-Path $stage $t.Report
        $text = if (Test-Path $report) { Get-Content $report -Raw } else { '' }
        $ok = -not $e.Error -and $text.Contains($t.Pass)
        Write-Verdict $ok "elevated $($t.Tool) Release|x64 /selftest" $(if ($e.Error) { $e.Error } elseif (-not $text) { 'no report written' } elseif (-not $ok) { 'report does not say pass' } else { '' })
    }
    Write-Host 'elevated lane: check the launcher log for dialogs (launch-dialogs.json beside the launcher)'
    Remove-Item $stage -Recurse -Force -ErrorAction SilentlyContinue
    $outDir = Split-Path $stage -Parent
    if (-not (Get-ChildItem $outDir -Force -ErrorAction SilentlyContinue)) { Remove-Item $outDir -ErrorAction SilentlyContinue }
}

# ---- per-tool integration scripts -------------------------------------------------
if ($NoIntegration) { Write-Host 'SKIP integration: -NoIntegration given' }
else {
    foreach ($s in Get-ChildItem $PSScriptRoot -Directory -Filter '*Tests' | ForEach-Object { Get-Item (Join-Path $_.FullName 'integration.ps1') -ErrorAction SilentlyContinue }) {
        $name = Split-Path $s.DirectoryName -Leaf
        if ($Only.Count -and $Only -notcontains $name) { continue }
        $global:LASTEXITCODE = 0
        try { & $s.FullName -Root $Root -Elevated:$Elevated; Write-Verdict ($LASTEXITCODE -eq 0) "integration $name" }
        catch { Write-Verdict $false "integration $name" $_.Exception.Message }
    }
}

$secs = [int]((Get-Date) - $started).TotalSeconds
Write-Host "run-tests: $passes passed, $($fails.Count) failed, $secs s, outputs under $Root"
if ($fails.Count) { $fails | ForEach-Object { Write-Host "  failed: $_" }; exit 1 }
exit 0
