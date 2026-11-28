# TestKit.ps1 -- helpers shared by the scripts under tests\. Dot-source it:
#     . (Join-Path $PSScriptRoot 'common\TestKit.ps1')
#
# Every program a script starts goes through quietrun (Invoke-Quiet), which runs
# it on a hidden desktop with stdin from NUL, kills it at a timeout and reports
# every message box it raised. Elevated runs go through the elevated launcher
# under a lock (Invoke-RewsElevated). Nothing here uses Start-Process.

$script:RewsTestsDir = Split-Path $PSScriptRoot -Parent
$script:RewsRepoDir = Split-Path $script:RewsTestsDir -Parent

function Get-RewsMSBuild {
    if ($global:RewsMSBuild) { return $global:RewsMSBuild }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    if (-not (Test-Path $vswhere)) { throw 'vswhere.exe not found. Install Visual Studio 2022 17.14 with the C++ tools and ATL.' }
    $m = & $vswhere -latest -version '[17.14,18.0)' `
        -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATL `
        -find 'MSBuild\Current\Bin\MSBuild.exe' | Select-Object -First 1
    if (-not $m) { throw 'No VS 2022 17.14 MSBuild with the v143 tools and ATL was found.' }
    $global:RewsMSBuild = $m
    return $m
}

function Get-RewsDumpbin {
    if ($global:RewsDumpbin) { return $global:RewsDumpbin }
    $vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
    $d = & $vswhere -latest -version '[17.14,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
        -find 'VC\Tools\MSVC\**\bin\Hostx64\x64\dumpbin.exe' | Select-Object -First 1
    if (-not $d) { throw 'dumpbin.exe not found. Install the VS 2022 17.14 C++ x64 tools.' }
    $global:RewsDumpbin = $d
    return $d
}

# Output folder of a project built with RewsBuildRoot (see Directory.Build.props).
function Get-RewsOutDir([string]$Project, [string]$Configuration, [string]$Platform, [string]$Root) {
    $name = [IO.Path]::GetFileNameWithoutExtension($Project)
    return Join-Path $Root "out\${name}_${Platform}_$Configuration"
}

# Incremental build of one configuration. Returns Ok, Exit, Warnings, Errors,
# First (the first three diagnostics), Log and OutDir.
function Invoke-RewsBuild {
    param(
        [Parameter(Mandatory)][string]$Project,
        [Parameter(Mandatory)][string]$Configuration,
        [Parameter(Mandatory)][string]$Platform,
        [Parameter(Mandatory)][string]$Root,
        [string[]]$Properties = @(),
        [switch]$Rebuild
    )
    $msbuild = Get-RewsMSBuild
    $name = [IO.Path]::GetFileNameWithoutExtension($Project)
    $logDir = Join-Path $Root 'logs'
    New-Item -ItemType Directory -Force $logDir | Out-Null
    $log = Join-Path $logDir "${name}_${Platform}_$Configuration.log"
    $target = if ($Rebuild) { 'Rebuild' } else { 'Build' }
    $props = @("/p:Configuration=$Configuration", "/p:Platform=$Platform", "/p:RewsBuildRoot=$Root",
        '/p:IgnoreWarnIntDirInTempDetected=true') + @($Properties | ForEach-Object { "/p:$_" })
    & $msbuild $Project /nologo /m:2 /nr:false /v:q "/t:$target" @props "/flp:LogFile=$log;Verbosity=normal" *> $null
    $rc = $LASTEXITCODE
    $lines = @(Get-Content $log -ErrorAction SilentlyContinue)
    $warn = @($lines | Where-Object { $_ -match ':\s*warning\s+[A-Z]+\d+' } | ForEach-Object { $_.Trim() } | Sort-Object -Unique)
    $err = @($lines | Where-Object { $_ -match ':\s*(fatal )?error\s+[A-Z]+\d+' } | ForEach-Object { $_.Trim() } | Sort-Object -Unique)
    [pscustomobject]@{
        Ok       = ($rc -eq 0 -and $err.Count -eq 0)
        Exit     = $rc
        Warnings = $warn.Count
        Errors   = $err.Count
        First    = (@($err) + @($warn) | Select-Object -First 3) -join ' || '
        Log      = $log
        OutDir   = Get-RewsOutDir $Project $Configuration $Platform $Root
    }
}

# Configurations a project declares, as "Configuration|Platform" strings.
function Get-RewsProjectConfigs([string]$Project) {
    $xml = [xml](Get-Content $Project -Raw)
    @($xml.Project.ItemGroup.ProjectConfiguration | Where-Object { $_ } | ForEach-Object { $_.Include })
}

# Builds tests\tools\quietrun Release x64 under Root when it is missing or older
# than its source, and returns the exe path.
function Get-RewsQuietRun([string]$Root = (Join-Path $env:TEMP 'rews-tests')) {
    $proj = Join-Path $PSScriptRoot '..\tools\quietrun\quietrun.vcxproj'
    $exe = Join-Path (Get-RewsOutDir $proj 'Release' 'x64' $Root) 'quietrun.exe'
    $src = Join-Path $PSScriptRoot '..\tools\quietrun\quietrun.cpp'
    if (-not (Test-Path $exe) -or (Get-Item $src).LastWriteTimeUtc -gt (Get-Item $exe).LastWriteTimeUtc) {
        $b = Invoke-RewsBuild -Project $proj -Configuration Release -Platform x64 -Root $Root
        if (-not $b.Ok) { throw "quietrun did not build: $($b.First) (log $($b.Log))" }
    }
    return $exe
}

# Runs one program through quietrun. Returns Exit, TimedOut, Dialogs (one
# "title :: text" string each), StdOut (text, or the file when -StdOutFile is
# given, which keeps the raw bytes) and StdErr (the program's own stderr).
function Invoke-Quiet {
    param(
        [Parameter(Mandatory)][string]$Exe,
        [string[]]$Arguments = @(),
        [int]$Timeout = 120,
        [string]$Cwd = '',
        [string]$StdOutFile = '',
        [string]$QuietRun = $global:RewsQuietRunExe
    )
    if (-not $QuietRun) { $QuietRun = Get-RewsQuietRun; $global:RewsQuietRunExe = $QuietRun }
    $tag = [Guid]::NewGuid().ToString('N')
    $json = Join-Path $env:TEMP "rews-q-$tag.json"
    $errFile = Join-Path $env:TEMP "rews-q-$tag.err"
    $qa = @('run', '--timeout', "$Timeout", '--json', $json)
    if ($Cwd) { $qa += @('--cwd', $Cwd) }
    $qa += '--'
    $qa += $Exe
    $out = $null
    if ($StdOutFile) {
        & $QuietRun @qa @Arguments > $StdOutFile 2> $errFile
    }
    else {
        $out = (& $QuietRun @qa @Arguments 2> $errFile) -join "`n"
    }
    $rc = $LASTEXITCODE
    $errLines = @(Get-Content $errFile -ErrorAction SilentlyContinue)
    Remove-Item $errFile -ErrorAction SilentlyContinue
    $r = $null
    if (Test-Path $json) { $r = Get-Content $json -Raw | ConvertFrom-Json; Remove-Item $json -ErrorAction SilentlyContinue }
    $dialogs = @()
    if ($r) { $dialogs = @($r.dialogs | ForEach-Object { "$($_.title) :: $($_.text)" }) }
    [pscustomobject]@{
        Exit     = if ($r) { [int64]$r.exit } else { $rc }
        TimedOut = if ($r) { [bool]$r.timeout } else { $rc -eq 258 }
        Dialogs  = $dialogs
        Started  = [bool]$r
        StdOut   = if ($StdOutFile) { $StdOutFile } else { $out }
        StdErr   = (@($errLines | Where-Object { $_ -notmatch '^\[quietrun\] ' }) -join "`n")
        Quiet    = (@($errLines | Where-Object { $_ -match '^\[quietrun\] ' }) -join "`n")
    }
}

# Machine type of a PE file: 'x64', 'Win32' or the raw value.
function Get-RewsPeMachine([string]$Path) {
    $fs = [IO.File]::OpenRead($Path)
    try {
        $br = [IO.BinaryReader]::new($fs)
        $fs.Position = 0x3C
        $fs.Position = $br.ReadInt32() + 4
        $m = $br.ReadUInt16()
    }
    finally { $fs.Dispose() }
    switch ($m) { 0x8664 { 'x64' } 0x14C { 'Win32' } default { '0x{0:X}' -f $m } }
}

# True when this PowerShell runs elevated.
function Test-RewsElevated {
    $id = [Security.Principal.WindowsIdentity]::GetCurrent()
    ([Security.Principal.WindowsPrincipal]$id).IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)
}

# The elevated launcher and its lock. Override with REWS_ELEVATED_LAUNCHER.
function Get-RewsLauncher {
    if ($env:REWS_ELEVATED_LAUNCHER) { return $env:REWS_ELEVATED_LAUNCHER }
    [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '..\..\..\rews\.tools\launch-elevated.ps1'))
}

# Starts Exe elevated through the launcher, with no UAC prompt, and waits for it
# to exit. The launcher has one request file, so the run holds a lock file for
# its whole length. The exe must sit under a root the launcher accepts (this
# repo is one). Returns Pid, Exited and Error. Dialogs of an elevated run land in
# the launcher's launch-dialogs.json when the new launcher is installed.
function Invoke-RewsElevated {
    param(
        [Parameter(Mandatory)][string]$Exe,
        [string[]]$Arguments = @(),
        [string]$WorkDir = '',
        [int]$WaitSec = 120
    )
    $launcher = Get-RewsLauncher
    if (-not (Test-Path $launcher)) { return [pscustomobject]@{ Pid = 0; Exited = $false; Error = "elevated launcher not found at $launcher (set REWS_ELEVATED_LAUNCHER)" } }
    $lockDir = Join-Path $PSScriptRoot '..\..\.full-review\locks'
    if (-not (Test-Path $lockDir)) { $lockDir = $env:TEMP }
    $lock = Join-Path $lockDir 'elevated.lock'
    $deadline = (Get-Date).AddSeconds(300)
    while ($true) {
        try { New-Item -ItemType File $lock -ErrorAction Stop | Out-Null; break }
        catch {
            if ((Get-Date) -gt $deadline) { return [pscustomobject]@{ Pid = 0; Exited = $false; Error = "could not take $lock within 300 s" } }
            Start-Sleep -Seconds 3
        }
    }
    try {
        $res = [string](& $launcher -Exe $Exe -ToolArgs $Arguments -WorkDir $WorkDir)
        if ($res -notmatch '^\d+$') { return [pscustomobject]@{ Pid = 0; Exited = $false; Error = "launcher: $res" } }
        $procId = [int]$res
        $end = (Get-Date).AddSeconds($WaitSec)
        while ((Get-Process -Id $procId -ErrorAction SilentlyContinue) -and (Get-Date) -lt $end) { Start-Sleep -Milliseconds 250 }
        $exited = -not (Get-Process -Id $procId -ErrorAction SilentlyContinue)
        [pscustomobject]@{ Pid = $procId; Exited = $exited; Error = if ($exited) { '' } else { "pid $procId still running after $WaitSec s" } }
    }
    finally { Remove-Item $lock -ErrorAction SilentlyContinue }
}

# Placeholders used by case files: {repo} {tests} {fixtures} {work} {out} {targets} {case}.
function Expand-RewsPlaceholders([string]$Text, [hashtable]$Map) {
    foreach ($k in $Map.Keys) { $Text = $Text.Replace("{$k}", [string]$Map[$k]) }
    return $Text
}
