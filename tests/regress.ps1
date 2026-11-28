# regress.ps1 -- runs each rebuild against its original on the same input and
# diffs the result (T-C2, T-M5, O-M12).
#
# The originals are not in the repo (freeware and Sysinternals licences). Point
# REWS_TARGETS (or -Targets) at the folder that holds them. Without it the
# script prints one SKIP line and exits 0, so the pre-push hook passes on a
# machine without the originals.
#
# Cases come from tests\regress.cases.psd1 and every tests\<Tool>Tests\regress.cases.psd1,
# so a group adds its cases without editing a shared file. The format is in
# the header of tests\regress.cases.psd1. For each case and each configuration:
#
#   1. build the rebuild (incremental, Release unless the case says otherwise)
#   2. skip the case when an original is missing or when a RequireAbsent key
#      exists (real data that must not be read or touched)
#   3. generate the case's input files into a fresh work folder per side,
#      seed its synthetic registry values
#   4. run the original and the rebuild through quietrun with the same
#      arguments, from their own work folder
#   5. normalise both outputs (built-in rules, the tool's table, the case's
#      rules) and compare stdout or the output file, stderr and the exit code
#   6. run the case's export checks on the rebuild's output
#   7. remove the seeded registry values
#
# Every verdict line names the SHA-256 prefix of both binaries, and
# results.csv under -Out keeps the full hashes, so a verdict is tied to the
# exact binary it judged. A dialog or a timeout on either side is a failure.
param(
    [string]$Targets = $env:REWS_TARGETS,
    [string]$BuildRoot = (Join-Path $env:TEMP 'rews-regress\build'),
    [string]$Out = (Join-Path $env:TEMP 'rews-regress\out'),
    [string[]]$Tool = @(),
    [string[]]$Case = @(),
    [switch]$NoBuild,
    [int]$Throttle = 4
)
$ErrorActionPreference = 'Stop'
if (-not $Targets -or -not (Test-Path $Targets)) {
    Write-Host 'SKIP regress: originals not present (set REWS_TARGETS to the folder that holds them)'
    exit 0
}
$kit = Join-Path $PSScriptRoot 'common\TestKit.ps1'
. $kit
. (Join-Path $PSScriptRoot 'common\ExportChecks.ps1')
$Targets = (Resolve-Path $Targets).Path
$started = Get-Date
$global:RewsQuietRunExe = Get-RewsQuietRun -Root (Join-Path $env:TEMP 'rews-tests')

# ---- load cases ---------------------------------------------------------------
$caseFiles = @(Get-Item (Join-Path $PSScriptRoot 'regress.cases.psd1')) +
@(Get-ChildItem $PSScriptRoot -Directory -Filter '*Tests' | ForEach-Object { Get-Item (Join-Path $_.FullName 'regress.cases.psd1') -ErrorAction SilentlyContinue })
$cases = [Collections.Generic.List[object]]::new()
$toolRules = @{}
foreach ($f in $caseFiles) {
    $data = Import-PowerShellDataFile $f.FullName
    if ($data.Normalize) { foreach ($k in $data.Normalize.Keys) { $toolRules[$k] = @($toolRules[$k]) + @($data.Normalize[$k]) | Where-Object { $_ } } }
    foreach ($c in @($data.Cases)) {
        if ($Tool.Count -and $Tool -notcontains $c.Tool) { continue }
        if ($Case.Count -and $Case -notcontains $c.Name) { continue }
        $c.CaseDir = $f.DirectoryName
        $cases.Add($c)
    }
}
Write-Host "regress: $($cases.Count) cases from $($caseFiles.Count) files, originals in $Targets"

function Get-CaseConfigs($c) { if ($c.Configs) { @($c.Configs) } else { @('Release|x64') } }
function Get-CaseProject($c) { if ($c.Project) { Join-Path $RewsRepoDir $c.Project } else { Join-Path $RewsRepoDir "src\$($c.Tool)\$($c.Tool).vcxproj" } }
function Get-CaseExe($c) { if ($c.Exe) { $c.Exe } else { "$($c.Tool).exe" } }

# ---- build ----------------------------------------------------------------------
$pairs = @($cases | ForEach-Object { $c = $_; Get-CaseConfigs $c | ForEach-Object { [pscustomobject]@{ Project = (Get-CaseProject $c); Config = $_ } } } |
    Sort-Object Project, Config -Unique)
$buildOk = @{}
if ($NoBuild) { foreach ($p in $pairs) { $buildOk["$($p.Project)|$($p.Config)"] = $true } }
else {
    $results = $pairs | Group-Object Project | ForEach-Object -ThrottleLimit $Throttle -Parallel {
        . $using:kit
        foreach ($p in $_.Group) {
            $conf, $plat = $p.Config -split '\|'
            $b = Invoke-RewsBuild -Project $p.Project -Configuration $conf -Platform $plat -Root $using:BuildRoot
            [pscustomobject]@{ Key = "$($p.Project)|$($p.Config)"; Build = $b }
        }
    }
    foreach ($r in $results) {
        $buildOk[$r.Key] = $r.Build.Ok
        if (-not $r.Build.Ok) { Write-Host "BUILD FAIL $($r.Key): $($r.Build.First) (log $($r.Build.Log))" }
    }
}

# ---- registry seeding -------------------------------------------------------------
function Add-Seed($entries) {
    $undo = [Collections.Generic.List[object]]::new()
    foreach ($e in @($entries | Where-Object { $_ })) {
        $key = $e.Key
        # Remember the highest key on the path that does not exist yet, so cleanup removes all of it.
        $probe = $key
        $created = $null
        while ($probe -and -not (Test-Path $probe)) { $created = $probe; $probe = Split-Path $probe -Parent }
        if ($created) { $undo.Add(@{ Remove = $created }) }
        else {
            $old = Get-ItemProperty -Path $key -Name $e.Name -ErrorAction SilentlyContinue
            $undo.Add(@{ Key = $key; Name = $e.Name; Had = [bool]$old; Old = if ($old) { $old.($e.Name) } else { $null } })
        }
        New-Item -Path $key -Force | Out-Null
        $value = if ($e.Type -eq 'Binary') { [Convert]::FromHexString($e.Value) } else { $e.Value }
        New-ItemProperty -Path $key -Name $e.Name -PropertyType $e.Type -Value $value -Force | Out-Null
    }
    return $undo
}

function Remove-Seed($undo) {
    foreach ($u in @($undo)) {
        if ($u.Remove) { Remove-Item -Path $u.Remove -Recurse -Force -ErrorAction SilentlyContinue }
        elseif ($u.Had) { Set-ItemProperty -Path $u.Key -Name $u.Name -Value $u.Old }
        else { Remove-ItemProperty -Path $u.Key -Name $u.Name -ErrorAction SilentlyContinue }
    }
}

# ---- input files ----------------------------------------------------------------------
function New-CaseFile($spec, [string]$dir, [hashtable]$map) {
    $path = Join-Path $dir $spec.Name
    switch ($spec.Kind) {
        'Text' {
            $enc = switch ($spec.Encoding) { 'utf16' { [Text.UnicodeEncoding]::new($false, [bool]$spec.Bom) } 'ascii' { [Text.Encoding]::ASCII } default { [Text.UTF8Encoding]::new([bool]$spec.Bom) } }
            [IO.File]::WriteAllText($path, (Expand-RewsPlaceholders $spec.Content $map), $enc)
        }
        'Hex' { [IO.File]::WriteAllBytes($path, [Convert]::FromHexString($spec.Value)) }
        'Copy' { Copy-Item (Expand-RewsPlaceholders $spec.From $map) $path }
        'StringsEdges' {
            # Seeded noise with ASCII and UTF-16LE runs planted on and around every
            # 64 KiB boundary, at odd and even offsets, as in the 3A Strings differential.
            $rng = [Random]::new([int]$spec.Seed)
            $buf = [byte[]]::new([int]$spec.Size)
            for ($i = 0; $i -lt $buf.Length; $i++) { $buf[$i] = [byte](($rng.Next(0, 2) -eq 0) ? $rng.Next(0, 32) : $rng.Next(127, 256)) }
            $n = 0
            for ($edge = 65536; $edge -lt $buf.Length - 64; $edge += 65536) {
                foreach ($delta in -9, -4, -1, 0, 1, 5) {
                    $s = "RewsEdge{0:D3}_{1}" -f $n++, ('abcdefghij'.Substring(0, $rng.Next(1, 10)))
                    $bytes = if ($n % 2) { [Text.Encoding]::ASCII.GetBytes($s) } else { [Text.Encoding]::Unicode.GetBytes($s) }
                    $at = $edge + $delta * 3 - [int]($bytes.Length / 2)
                    [Array]::Copy($bytes, 0, $buf, $at, $bytes.Length)
                }
            }
            [IO.File]::WriteAllBytes($path, $buf)
        }
        default { throw "unknown file kind $($spec.Kind) in case input $($spec.Name)" }
    }
}

# ---- normalisation ----------------------------------------------------------------------
function Get-Normalised([byte[]]$bytes, [string]$encoding, [string[]]$literals, $rules) {
    $text = if ($encoding -eq 'utf16') { [Text.Encoding]::Unicode.GetString($bytes) } else { [Text.Encoding]::Latin1.GetString($bytes) }
    foreach ($l in $literals | Where-Object { $_ } | Sort-Object Length -Descending) {
        $text = [regex]::Replace($text, [regex]::Escape($l), '<exe>', 'IgnoreCase')
    }
    foreach ($r in @($rules) | Where-Object { $_ }) { $text = [regex]::Replace($text, $r.Pattern, [string]$r.Replace) }
    return $text
}

function Get-FirstDiff([string]$a, [string]$b) {
    $la = $a -split "`n"
    $lb = $b -split "`n"
    for ($i = 0; $i -lt [Math]::Max($la.Count, $lb.Count); $i++) {
        if ($la[$i] -cne $lb[$i]) { return "line $($i + 1): orig [$($la[$i])] new [$($lb[$i])]".Replace("`r", '') }
    }
    return 'same lines, different line endings or trailing bytes'
}

# ---- run ----------------------------------------------------------------------------------
$results = [Collections.Generic.List[object]]::new()
$fail = 0
$skip = 0
foreach ($c in $cases) {
    $origPath = Join-Path $Targets $c.Orig
    if (-not (Test-Path $origPath)) { Write-Host "SKIP $($c.Name): original $($c.Orig) not under REWS_TARGETS"; $skip++; continue }
    $present = @($c.RequireAbsent | Where-Object { $_ -and (Test-Path $_) })
    if ($present.Count) { Write-Host "SKIP $($c.Name): $($present[0]) exists, real data must not be read, case not run"; $skip++; continue }
    $undo = $null
    try {
        $undo = Add-Seed $c.Registry
        foreach ($cfg in Get-CaseConfigs $c) {
            $conf, $plat = $cfg -split '\|'
            $proj = Get-CaseProject $c
            $tag = "$($c.Name) $cfg"
            if (-not $buildOk["$proj|$cfg"]) { Write-Host "FAIL $tag rebuild did not build"; $fail++; continue }
            $newPath = Join-Path (Get-RewsOutDir $proj $conf $plat $BuildRoot) (Get-CaseExe $c)
            if (-not (Test-Path $newPath)) { Write-Host "FAIL $tag missing $newPath"; $fail++; continue }
            $sides = [ordered]@{ orig = $origPath; new = $newPath }
            $res = @{}
            foreach ($side in $sides.Keys) {
                $exe = $sides[$side]
                $work = Join-Path $Out "$($c.Name)\$conf-$plat\$side"
                Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
                New-Item -ItemType Directory -Force $work | Out-Null
                $map = @{ repo = $RewsRepoDir; tests = $PSScriptRoot; fixtures = (Join-Path $PSScriptRoot 'fixtures'); work = $work; targets = $Targets; case = $c.CaseDir }
                foreach ($fs in @($c.Files) | Where-Object { $_ }) { New-CaseFile $fs $work $map }
                $toolArgs = @($c.Args | ForEach-Object { Expand-RewsPlaceholders $_ $map })
                $stdout = Join-Path $work 'stdout.bin'
                $r = Invoke-Quiet -Exe $exe -Arguments $toolArgs -Cwd $work -Timeout ($c.Timeout ?? 60) -StdOutFile $stdout
                # PowerShell makes no file for a run that printed nothing on stdout.
                # A run that started and printed only to stderr has empty stdout.
                if ($r.Started -and -not (Test-Path $stdout)) { [IO.File]::WriteAllBytes($stdout, [byte[]]::new(0)) }
                $outFile = if ($c.Output -and $c.Output -ne 'stdout') { Expand-RewsPlaceholders $c.Output $map } else { $stdout }
                $missing = -not (Test-Path $outFile)
                $bytes = if (-not $missing) { [IO.File]::ReadAllBytes($outFile) } else { $null }
                $literals = @($exe, (Split-Path $exe -Leaf), $work)
                $rules = @($toolRules[$c.Tool]) + @($c.Normalize)
                $res[$side] = [pscustomobject]@{
                    Run = $r; OutFile = $outFile; Missing = $missing
                    Text = if ($bytes) { Get-Normalised $bytes $c.Encoding $literals $rules } else { '' }
                    Err = Get-Normalised ([Text.Encoding]::UTF8.GetBytes($r.StdErr)) 'latin1' $literals $rules
                    Hash = (Get-FileHash $exe -Algorithm SHA256).Hash
                }
            }
            $o = $res.orig
            $n = $res.new
            $why = @()
            foreach ($side in 'orig', 'new') {
                $s = $res[$side]
                if ($s.Run.TimedOut) { $why += "$side timeout" }
                if ($s.Run.Dialogs.Count) { $why += "$side dialog [$($s.Run.Dialogs -join ' | ')]" }
                if ($s.Missing) { $why += "$side wrote no $([IO.Path]::GetFileName($s.OutFile))" }
            }
            if (-not $c.IgnoreExit -and $o.Run.Exit -ne $n.Run.Exit) { $why += "exit orig $($o.Run.Exit) new $($n.Run.Exit)" }
            if ($o.Text -cne $n.Text) { $why += "output differs, $(Get-FirstDiff $o.Text $n.Text)" }
            if (-not $c.IgnoreStdErr -and $o.Err -cne $n.Err) { $why += "stderr differs, $(Get-FirstDiff $o.Err $n.Err)" }
            if ($c.Checks -and -not $n.Missing) { $why += @(Invoke-ExportChecks $n.OutFile $c.Checks) }
            $ok = $why.Count -eq 0
            if (-not $ok) { $fail++ }
            $line = '{0} {1} new={2} orig={3} {4}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $tag, $n.Hash.Substring(0, 12), $o.Hash.Substring(0, 12), ($why -join '; ')
            Write-Host $line.TrimEnd()
            $results.Add([pscustomobject]@{ Verdict = $(if ($ok) { 'PASS' } else { 'FAIL' }); Case = $c.Name; Config = $cfg; New = $newPath; NewSha256 = $n.Hash; Orig = $origPath; OrigSha256 = $o.Hash; Why = ($why -join '; ') })
        }
    }
    finally { if ($undo) { Remove-Seed $undo } }
}

New-Item -ItemType Directory -Force $Out | Out-Null
$results | Export-Csv -NoTypeInformation (Join-Path $Out 'results.csv')
$pass = @($results | Where-Object Verdict -eq 'PASS').Count
$secs = [int]((Get-Date) - $started).TotalSeconds
Write-Host "regress: $pass passed, $fail failed, $skip skipped, $secs s, details in $Out"
if ($fail) { exit 1 }
exit 0
