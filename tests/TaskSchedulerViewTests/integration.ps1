# TaskSchedulerView integration: one synthetic task, created here and deleted at
# the end, no other task touched.
#
# The task lives in the root folder as RewsSynthetic-G6, is disabled, has a
# one-time trigger in 2099 and an action that points at a file that does not
# exist, so it never runs. Its Author and Description carry markup, quotes, a
# fullwidth less-than and greater-than pair, a backslash, a tab and a line break.
#
# Checks, all through quietrun:
#   1. /shtml, /sxml, /sjson and /scomma with SaveFileEncoding 0 and 1 (ANSI):
#      no raw markup in the rebuild's HTML or XML, and with REWS_TARGETS set the
#      rebuild matches the original on the synthetic row, apart from the
#      recorded deviations (credit link, ANSI narrowing). The XML is not parsed
#      strictly here: the line break becomes <br> as in the original.
#   2. /Disable and /Enable on the synthetic task exit 0 and change its state.
#      /Disable on a task that does not exist exits 1 (Q-M22, the original
#      exits 0).
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\common\TestKit.ps1')
. (Join-Path $PSScriptRoot '..\common\ExportChecks.ps1')
$global:RewsQuietRunExe = Get-RewsQuietRun -Root $Root

$proj = Join-Path $PSScriptRoot '..\..\src\TaskSchedulerView\TaskSchedulerView.vcxproj'
$b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
if (-not $b.Ok) { Write-Host "FAIL build $($b.First)"; exit 1 }
$exe = Join-Path $b.OutDir 'TaskSchedulerView.exe'
$orig = if ($env:REWS_TARGETS) { Join-Path $env:REWS_TARGETS 'taskschedulerview-x64\TaskSchedulerView.exe' } else { '' }

$name = 'RewsSynthetic-G6'
$work = Join-Path $Root 'integration\TaskSchedulerView'
Remove-Item $work -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force $work | Out-Null
$fail = 0
function Check([bool]$ok, [string]$what) {
    if ($ok) { Write-Host "  ok   $what" } else { Write-Host "  FAIL $what"; $script:fail++ }
}

$author = 'http://x.test/"><x-inj a="1">'
$desc = "<x-inj a=`"1`"> a&b `"q`" $([char]0xFF1C)x-inj$([char]0xFF1E) back\slash`ttab`r`nline2"
if (Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue) {
    Write-Host "FAIL a task named $name already exists, not touching it"; exit 1
}
$action = New-ScheduledTaskAction -Execute 'C:\rews-missing\none.exe' -Argument '"quoted" arg'
$trigger = New-ScheduledTaskTrigger -Once -At ([datetime]'2099-01-01T03:00:00')
$settings = New-ScheduledTaskSettingsSet -Disable
$task = New-ScheduledTask -Action $action -Trigger $trigger -Settings $settings -Description $desc
$task.Author = $author
try {
    Register-ScheduledTask -TaskName $name -TaskPath '\' -InputObject $task | Out-Null
    $cols = 'Task Name,Task Folder,Author,Description,Executable File,Executable Arguments,Status'

    function Export($tool, [string]$switch, [string]$file, [int]$encoding) {
        $cfg = Join-Path $work 'tsv.cfg'
        [IO.File]::WriteAllText($cfg, "[General]`r`nSaveFileEncoding=$encoding`r`n")
        $r = Invoke-Quiet -Exe $tool -Arguments @('/cfg', $cfg, '/Columns', $cols, $switch, $file) -Timeout 120
        Check ($r.Exit -eq 0 -and -not $r.TimedOut -and $r.Dialogs.Count -eq 0) "$(Split-Path $tool -Leaf) $switch enc $encoding ran"
        return [IO.File]::ReadAllBytes($file)
    }
    function SynthRow([byte[]]$bytes, [string]$fmt) {
        $text = if ($fmt -eq 'csv') { [Text.Encoding]::UTF8.GetString($bytes) } else { [Text.Encoding]::Unicode.GetString($bytes) }
        $text = $text -replace 'https://github\.com/0xntpower/WinSysTools|https://www\.nirsoft\.net/', '<home>'
        $i = $text.IndexOf($name)
        if ($i -lt 0) { return '' }
        $end = $text.IndexOf("`n", $text.IndexOf("`n", $i) + 1)
        return $text.Substring([Math]::Max(0, $i - 120), [Math]::Min($text.Length, $end + 400) - [Math]::Max(0, $i - 120))
    }

    # The original's /s* export ignores SaveFileEncoding, so encoding 1 (ANSI in
    # the GUI) must give the same bytes as the default here.
    $default = @{}
    foreach ($enc in 0, 1) {
        foreach ($f in @(@{ S = '/shtml'; E = 'html' }, @{ S = '/sxml'; E = 'xml' }, @{ S = '/sjson'; E = 'json' }, @{ S = '/scomma'; E = 'csv' })) {
            $out = Join-Path $work "new-$enc.$($f.E)"
            $bytes = Export $exe $f.S $out $enc
            if ($enc -eq 0) { $default[$f.E] = $bytes }
            else { Check ([Convert]::ToHexString($bytes) -eq [Convert]::ToHexString($default[$f.E])) "rebuild $($f.S) ignores SaveFileEncoding" }
            if ($f.E -in 'html', 'xml') {
                Check (-not [Text.Encoding]::Unicode.GetString($bytes).Contains('<x-inj')) "rebuild $($f.S) enc $enc has no raw markup"
            }
            if ($orig -and (Test-Path $orig)) {
                $o = Join-Path $work "orig-$enc.$($f.E)"
                $ob = Export $orig $f.S $o $enc
                $a = SynthRow $ob $f.E
                $n = SynthRow $bytes $f.E
                Check ($a -ceq $n -and $a.Length -gt 0) "synthetic row $($f.S) enc $enc matches the original"
                if ($a -cne $n) { Write-Host "    orig: $($a.Replace("`r",'\r').Replace("`n",'\n').Substring(0, [Math]::Min(400, $a.Length)))"; Write-Host "    new:  $($n.Replace("`r",'\r').Replace("`n",'\n').Substring(0, [Math]::Min(400, $n.Length)))" }
            }
        }
    }

    # Task operations on the synthetic task only.
    $r = Invoke-Quiet -Exe $exe -Arguments @('/Enable', "\$name") -Timeout 60
    Check ($r.Exit -eq 0 -and (Get-ScheduledTask -TaskName $name -TaskPath '\').State -ne 'Disabled') '/Enable exits 0 and enables the task'
    $r = Invoke-Quiet -Exe $exe -Arguments @('/Disable', $name) -Timeout 60
    Check ($r.Exit -eq 0 -and (Get-ScheduledTask -TaskName $name -TaskPath '\').State -eq 'Disabled') '/Disable by bare name exits 0 and disables the task'
    $r = Invoke-Quiet -Exe $exe -Arguments @('/Disable', '\RewsSynthetic-G6-missing') -Timeout 60
    Check ($r.Exit -eq 1) '/Disable on a missing task exits 1'
}
finally {
    Unregister-ScheduledTask -TaskName $name -TaskPath '\' -Confirm:$false -ErrorAction SilentlyContinue
}
Check (-not (Get-ScheduledTask -TaskName $name -TaskPath '\' -ErrorAction SilentlyContinue)) 'synthetic task removed'
if ($fail) { exit 1 }
exit 0
