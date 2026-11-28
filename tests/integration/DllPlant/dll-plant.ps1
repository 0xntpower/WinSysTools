# dll-plant.ps1 -- plants a marker DLL under the name a tool loads, beside a copy
# of the tool and in its current folder, runs the tool and fails if the marker
# fired (T-H3 for S-H3, and S-L41 for static imports).
#
#   dll-plant.ps1 -Tool Coreinfo -DllName version.dll -ToolArgs '-nobanner','-c'
#   dll-plant.ps1 -Tool ShadowCopyView -DllName VssApi.dll -ToolArgs '/scomma','{case}\out.csv' -Elevated
#   dll-plant.ps1 -Exe <path> -DllName mapi32.dll -ToolArgs ...
#   dll-plant.ps1 -SelfTest
#
# -Tool builds src\<Tool>\<Tool>.vcxproj in -Configuration (Release by default,
# Debug carries the same load flag since O-M5) for the tool's first platform or
# -Platform. The marker is built for the exe's architecture, because a DLL of the
# other one never loads and would pass the case by accident. {case} in
# -ToolArgs expands to the case folder.
#
# -Elevated runs the tool through the elevated launcher, for the
# requireAdministrator tools. The case folder then sits under tests\out\, a root
# the launcher accepts, and is removed afterwards. Without -Elevated the run
# goes through quietrun on the hidden desktop.
#
# -SelfTest checks the harness with loadprobe.exe: an unhardened bare LoadLibrary
# must be caught, a hardened one must pass.
# Exit 0 on pass, 1 on fail.
param(
    [string]$Tool = '',
    [string]$Exe = '',
    [string]$DllName = '',
    [string[]]$ToolArgs = @(),
    [string]$Configuration = 'Release',
    [string]$Platform = '',
    [int]$Timeout = 60,
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated,
    [switch]$SelfTest
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot '..\..\common\TestKit.ps1')

function Get-Marker([string]$machine) {
    $b = Invoke-RewsBuild -Project (Join-Path $PSScriptRoot 'Marker.vcxproj') -Configuration Release -Platform $machine -Root $Root
    if (-not $b.Ok) { throw "marker.dll did not build: $($b.First)" }
    Join-Path $b.OutDir 'marker.dll'
}

# Plants, runs and checks one case. Returns $true when no marker fired.
function Invoke-Plant([string]$exe, [string]$dll, [string[]]$toolArgs, [bool]$elevated, [string]$label, [bool]$expectCaught = $false) {
    $machine = Get-RewsPeMachine $exe
    $marker = Get-Marker $machine
    $stageRoot = if ($elevated) { Join-Path $RewsTestsDir 'out\plant' } else { Join-Path $env:TEMP 'rews-plant' }
    $case = Join-Path $stageRoot ("{0}-{1}-{2}" -f [IO.Path]::GetFileNameWithoutExtension($exe), [IO.Path]::GetFileNameWithoutExtension($dll), $PID)
    Remove-Item $case -Recurse -Force -ErrorAction SilentlyContinue
    $app = New-Item -ItemType Directory -Force (Join-Path $case 'app')
    $cwd = New-Item -ItemType Directory -Force (Join-Path $case 'cwd')
    $copy = Join-Path $app (Split-Path $exe -Leaf)
    Copy-Item $exe $copy
    Copy-Item $marker (Join-Path $app $dll)
    Copy-Item $marker (Join-Path $cwd $dll)
    $expanded = @($toolArgs | ForEach-Object { $_.Replace('{case}', $case) })
    $why = @()
    try {
        if ($elevated) {
            $e = Invoke-RewsElevated -Exe $copy -Arguments $expanded -WorkDir $cwd -WaitSec $Timeout
            if ($e.Error) { $why += $e.Error }
            $exit = 'elevated'
        }
        else {
            # A static import of the planted name is bound before DllMain could run,
            # and the process then dies in import snapping with no marker written.
            # So the same run without the plants is the baseline, and any change of
            # exit code means the planted file was mapped.
            $base = Join-Path $case 'base'
            New-Item -ItemType Directory -Force $base | Out-Null
            Copy-Item $exe $base
            $b0 = Invoke-Quiet -Exe (Join-Path $base (Split-Path $exe -Leaf)) -Arguments $expanded -Cwd $base -Timeout $Timeout
            $r = Invoke-Quiet -Exe $copy -Arguments $expanded -Cwd $cwd -Timeout $Timeout
            if ($r.TimedOut) { $why += 'timeout' }
            if ($r.Dialogs.Count) { $why += "dialog [$($r.Dialogs -join ' | ')]" }
            $exit = '0x{0:X}' -f $r.Exit
            if (-not $expectCaught -and $r.Exit -ne $b0.Exit) { $why += ('exit 0x{0:X} unplanted against {1} planted, the planted file was mapped' -f $b0.Exit, $exit) }
        }
        $fired = @(foreach ($d in $app, $cwd) {
                $m = Join-Path $d 'loaded.marker'
                if (Test-Path $m) { "$(Split-Path $d -Leaf) folder" }
            })
        if ($expectCaught) { if (-not $fired.Count) { $why += 'the marker did not fire, the harness missed a plantable load' } }
        elseif ($fired.Count) { $why += "loaded the planted $dll from the $($fired -join ' and the ')" }
        $ok = $why.Count -eq 0
        Write-Host ('{0} dll-plant {1} ({2} {3}, exit {4}) {5}' -f ($(if ($ok) { 'PASS' } else { 'FAIL' })), $label, $machine, $dll, $exit, ($why -join ', ')).TrimEnd()
        return $ok
    }
    finally {
        Remove-Item $case -Recurse -Force -ErrorAction SilentlyContinue
        foreach ($dir in $stageRoot, (Split-Path $stageRoot -Parent)) {
            if ($elevated -and -not (Get-ChildItem $dir -Force -ErrorAction SilentlyContinue)) { Remove-Item $dir -ErrorAction SilentlyContinue }
        }
    }
}

if ($SelfTest) {
    $b = Invoke-RewsBuild -Project (Join-Path $PSScriptRoot 'LoadProbe.vcxproj') -Configuration Release -Platform x64 -Root $Root
    if (-not $b.Ok) { Write-Host "FAIL dll-plant: loadprobe.exe did not build: $($b.First)"; exit 1 }
    $probe = Join-Path $b.OutDir 'loadprobe.exe'
    $a = Invoke-Plant $probe 'rewsplant.dll' @('rewsplant.dll') $false 'self-test, bare LoadLibrary' $true
    $c = Invoke-Plant $probe 'rewsplant.dll' @('rewsplant.dll', '--harden') $false 'self-test, hardened LoadLibrary'
    exit [int](-not ($a -and $c))
}

if (-not $DllName -or (-not $Tool -and -not $Exe)) { Write-Host 'FAIL dll-plant: give -DllName and -Tool or -Exe, or -SelfTest'; exit 1 }
if ($Elevated -and -not (Test-Path (Get-RewsLauncher))) { Write-Host "FAIL dll-plant: -Elevated needs the elevated launcher at $(Get-RewsLauncher)"; exit 1 }
if ($Tool) {
    $proj = Join-Path $RewsRepoDir "src\$Tool\$Tool.vcxproj"
    if (-not $Platform) { $Platform = ((Get-RewsProjectConfigs $proj | Where-Object { $_ -like "$Configuration|*" } | Select-Object -First 1) -split '\|')[1] }
    $tb = Invoke-RewsBuild -Project $proj -Configuration $Configuration -Platform $Platform -Root $Root
    if (-not $tb.Ok) { Write-Host "FAIL dll-plant: $Tool did not build: $($tb.First)"; exit 1 }
    $Exe = Join-Path $tb.OutDir "$Tool.exe"
}
$ok = Invoke-Plant $Exe $DllName $ToolArgs $Elevated.IsPresent "$(Split-Path $Exe -Leaf) $Configuration"
exit [int](-not $ok)
