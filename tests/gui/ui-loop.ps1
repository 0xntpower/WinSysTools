# ui-loop.ps1 -- window geometry and toolbar check, original against rebuild,
# with the config cleared (T-M7).
#
# Cases come from tests\gui\ui.cases.psd1 and every tests\<Tool>Tests\ui.cases.psd1:
#
#   Name        unique
#   Tool        src\<Tool>\<Tool>.vcxproj, Exe when the exe is not <Tool>.exe
#   Orig        the original, relative to REWS_TARGETS. Without REWS_TARGETS
#               only the rebuild is measured.
#   Class       the frame's window class
#   Configs     'Configuration|Platform' list, default Release|x64
#   Args        arguments for both sides
#   ConfigKeys  registry keys that hold either side's settings. Each is exported,
#               removed for the run and imported back afterwards.
#   ConfigFiles settings files outside the exe folder (WinObj's
#               %LOCALAPPDATA%\Sysinternals\WinObj.ini). Environment variables
#               are expanded. Each is moved aside for the run, anything a run
#               left at that path is removed, and the file is moved back.
#   ToolbarRgb  the colour the rebuild's toolbar empty area must read, normally
#               @(240,240,240). Omit it for a frame with no toolbar. When the
#               original was measured too, the two pixels must also be equal.
#   CompareXY   also compare the position (leave it off for CW_USEDEFAULT frames)
#
# Each side runs from a copy of its exe in a fresh folder, so a .cfg beside the
# exe never applies, and uiprobe terminates the tool after measuring, so the
# tool never writes its config. Everything runs on quietrun's hidden desktop.
# The sensitive tools are refused here: run their GUI checks in the VM.
# Exit 0 when every case passes or is skipped, 1 otherwise.
param(
    [string]$Targets = $env:REWS_TARGETS,
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [string[]]$Case = @()
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
$sensitive = 'ProductKeyScanner', 'CredentialsFileView', 'VNCPassView', 'rdpv', 'SniffPass', 'smsniff', 'OutlookAttachView'

$files = @(Get-Item (Join-Path $PSScriptRoot 'ui.cases.psd1')) +
@(Get-ChildItem $RewsTestsDir -Directory -Filter '*Tests' | ForEach-Object { Get-Item (Join-Path $_.FullName 'ui.cases.psd1') -ErrorAction SilentlyContinue })
$cases = @($files | ForEach-Object { (Import-PowerShellDataFile $_.FullName).Cases } | Where-Object { $_ -and (-not $Case.Count -or $Case -contains $_.Name) })

$pb = Invoke-RewsBuild -Project (Join-Path $PSScriptRoot 'uiprobe\uiprobe.vcxproj') -Configuration Release -Platform x64 -Root $Root
if (-not $pb.Ok) { Write-Host "FAIL ui-loop: uiprobe did not build: $($pb.First)"; exit 1 }
$probe = Join-Path $pb.OutDir 'uiprobe.exe'
if (-not $Targets -or -not (Test-Path $Targets)) { Write-Host 'NOTE ui-loop: REWS_TARGETS not set, measuring the rebuilds only'; $Targets = '' }

function Measure-Side([string]$exe, [string]$cls, [string[]]$toolArgs, [string]$dir) {
    Remove-Item $dir -Recurse -Force -ErrorAction SilentlyContinue
    New-Item -ItemType Directory -Force $dir | Out-Null
    $copy = Join-Path $dir (Split-Path $exe -Leaf)
    Copy-Item $exe $copy
    $pa = @()
    if ($cls) { $pa += @('--class', $cls) }
    $pa += @('--', $copy) + $toolArgs
    $r = Invoke-Quiet -Exe $probe -Arguments $pa -Timeout 60 -Cwd $dir
    $j = $null
    $line = ($r.StdOut -split "`n" | Where-Object { $_ -like '{*' } | Select-Object -First 1)
    if ($line) { $j = $line | ConvertFrom-Json }
    [pscustomobject]@{ Run = $r; J = $j }
}

$fail = 0
$skip = 0
foreach ($c in $cases) {
    if ($sensitive -contains $c.Tool) { Write-Host "SKIP $($c.Name): $($c.Tool) is a sensitive tool, run its GUI check in the VM"; $skip++; continue }
    $proj = Join-Path $RewsRepoDir "src\$($c.Tool)\$($c.Tool).vcxproj"
    $exeName = if ($c.Exe) { $c.Exe } else { "$($c.Tool).exe" }
    $backups = @()
    try {
        foreach ($k in @($c.ConfigKeys) | Where-Object { $_ }) {
            if (-not (Test-Path $k)) { continue }
            $file = Join-Path $env:TEMP ("rews-ui-{0}-{1}.reg" -f $PID, $backups.Count)
            $native = $k -replace '^HKCU:\\', 'HKCU\' -replace '^HKLM:\\', 'HKLM\'
            & reg.exe export $native $file /y *> $null
            if ($LASTEXITCODE -ne 0) { throw "could not back up $k, case not run" }
            $backups += @{ Key = $k; File = $file }
            Remove-Item $k -Recurse -Force
        }
        foreach ($f in @($c.ConfigFiles) | Where-Object { $_ }) {
            $path = [Environment]::ExpandEnvironmentVariables($f)
            $saved = if (Test-Path -LiteralPath $path) { "$path.rews-ui-$PID" } else { '' }
            if ($saved) {
                if (Test-Path -LiteralPath $saved) { throw "$saved already exists from an earlier run, restore it by hand, case not run" }
                Move-Item -LiteralPath $path $saved
            }
            $backups += @{ Path = $path; Saved = $saved }
        }
        foreach ($cfg in @($(if ($c.Configs) { $c.Configs } else { 'Release|x64' }))) {
            $conf, $plat = $cfg -split '\|'
            $tag = "$($c.Name) $cfg"
            $b = Invoke-RewsBuild -Project $proj -Configuration $conf -Platform $plat -Root $Root
            if (-not $b.Ok) { Write-Host "FAIL $tag rebuild did not build: $($b.First)"; $fail++; continue }
            $work = Join-Path $env:TEMP "rews-ui\$($c.Name)\$conf-$plat"
            $new = Measure-Side (Join-Path $b.OutDir $exeName) $c.Class @($c.Args) (Join-Path $work 'new')
            $orig = if ($Targets -and $c.Orig) { Measure-Side (Join-Path $Targets $c.Orig) $c.Class @($c.Args) (Join-Path $work 'orig') } else { $null }
            $why = @()
            foreach ($s in @(@{ n = 'new'; v = $new }, @{ n = 'orig'; v = $orig }) | Where-Object { $_.v }) {
                if ($s.v.Run.TimedOut) { $why += "$($s.n) timeout" }
                if ($s.v.Run.Dialogs.Count) { $why += "$($s.n) dialog [$($s.v.Run.Dialogs -join ' | ')]" }
                if (-not $s.v.J -or $s.v.J.error) { $why += "$($s.n) not measured: $(if ($s.v.J) { $s.v.J.error } else { $s.v.Run.StdErr })" }
            }
            if (-not $why.Count) {
                $nj = $new.J
                if ($orig) {
                    $oj = $orig.J
                    if ($nj.w -ne $oj.w -or $nj.h -ne $oj.h) { $why += "size new $($nj.w)x$($nj.h) orig $($oj.w)x$($oj.h)" }
                    if ($nj.show -ne $oj.show) { $why += "showCmd new $($nj.show) orig $($oj.show)" }
                    if ($c.CompareXY -and ($nj.x -ne $oj.x -or $nj.y -ne $oj.y)) { $why += "position new $($nj.x),$($nj.y) orig $($oj.x),$($oj.y)" }
                    if ($nj.toolbar.found -ne $oj.toolbar.found) { $why += "toolbar present new $($nj.toolbar.found) orig $($oj.toolbar.found)" }
                    elseif ($nj.toolbar.found -and ($nj.toolbar.pixel -join ',') -ne ($oj.toolbar.pixel -join ',')) {
                        $why += "toolbar new $($nj.toolbar.pixel -join ',') orig $($oj.toolbar.pixel -join ',')"
                    }
                }
                if ($c.ToolbarRgb) {
                    $want = ($c.ToolbarRgb -join ',')
                    $got = if ($nj.toolbar.found) { ($nj.toolbar.pixel -join ',') } else { 'no toolbar' }
                    if ($got -ne $want) { $why += "toolbar $got, want $want" }
                    if ($nj.toolbar.found -and $nj.toolbar.lastButtonRight -ge $nj.toolbar.sampleX) { $why += 'no empty toolbar area to sample' }
                }
            }
            $summary = if ($new.J -and -not $new.J.error) { "new $($new.J.w)x$($new.J.h) show $($new.J.show) toolbar $($new.J.toolbar.pixel -join ',')" } else { '' }
            if ($orig -and $orig.J -and -not $orig.J.error) { $summary += ", orig $($orig.J.w)x$($orig.J.h) show $($orig.J.show) toolbar $($orig.J.toolbar.pixel -join ',')" }
            $mode = if ($new.J -and $new.J.appsLight -eq 0) { 'dark mode' } else { 'light mode' }
            $ok = $why.Count -eq 0
            if (-not $ok) { $fail++ }
            Write-Host ('{0} {1} ({2}) {3} {4}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $tag, $mode, $summary, ($why -join '; ')).TrimEnd()
        }
    }
    catch { Write-Host "FAIL $($c.Name): $($_.Exception.Message)"; $fail++ }
    finally {
        foreach ($bk in $backups) {
            if ($bk.Path) {
                Remove-Item -LiteralPath $bk.Path -Force -ErrorAction SilentlyContinue
                if ($bk.Saved) {
                    try { Move-Item -LiteralPath $bk.Saved $bk.Path -Force }
                    catch { Write-Host "WARNING could not restore $($bk.Path) from $($bk.Saved), move it back by hand" }
                }
                continue
            }
            Remove-Item $bk.Key -Recurse -Force -ErrorAction SilentlyContinue
            & reg.exe import $bk.File *> $null
            if ($LASTEXITCODE -ne 0) { Write-Host "WARNING could not restore $($bk.Key) from $($bk.File), import it by hand" }
            else { Remove-Item $bk.File -ErrorAction SilentlyContinue }
        }
    }
}
Write-Host "ui-loop: $($cases.Count) cases, $fail failed, $skip skipped"
exit [int]($fail -ne 0)
