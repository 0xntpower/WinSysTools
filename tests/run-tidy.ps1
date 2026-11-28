# run-tidy.ps1 -- clang-tidy with the repo .clang-tidy (HRC 15.2.1 baseline), B-L9.
#
#   run-tidy.ps1                  the B-H2 parser list, baseline checks plus
#                                 cppcoreguidelines-pro-bounds-pointer-arithmetic,
#                                 diagnostics shown for the parser file only
#   run-tidy.ps1 -Tool smsniff    every .cpp of src\smsniff\ with the baseline,
#                                 diagnostics for any project file it includes
#   run-tidy.ps1 -Files src\x\a.cpp,...   given translation units, baseline
#
# The pointer-arithmetic check runs only on the parser list because the
# baseline leaves it out on purpose: elsewhere it is noise. WTL and ATL are
# passed as system headers, the SDK and the CRT come from the vcvars INCLUDE,
# so their diagnostics are never shown. As in the tool projects, the only include
# path added is WTL, since a tool folder on the path would let <dpapi.h> resolve to
# rdpv's own Dpapi.h on a case-insensitive disk. A tool with no x64 configuration is
# checked as 32-bit, so its static_asserts and structure sizes hold.
#
# clang-tidy comes from the VS 2022 17.14 install (C++ Clang tools), or
# -ClangTidy. -ConfigFile tries another configuration. Prints one line per diagnostic (file:line check message) and a
# count per check. Exit 1 when there is any diagnostic or a file fails to parse.
param(
    [string]$Tool = '',
    [string[]]$Files = @(),
    [string]$ClangTidy = '',
    [string]$ConfigFile = ''
)
$ErrorActionPreference = 'Stop'
. (Join-Path $PSScriptRoot 'common\TestKit.ps1')
if (-not $ConfigFile) { $ConfigFile = Join-Path $RewsRepoDir '.clang-tidy' }
$src = Join-Path $RewsRepoDir 'src'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs = & $vswhere -latest -version '[17.14,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath
if (-not $vs) { Write-Host 'FAIL run-tidy: no VS 2022 17.14 with the C++ x64 tools was found'; exit 1 }
if (-not $ClangTidy) { $ClangTidy = Join-Path $vs 'VC\Tools\Llvm\x64\bin\clang-tidy.exe' }
if (-not (Test-Path $ClangTidy)) { Write-Host "FAIL run-tidy: $ClangTidy not found. Install the C++ Clang tools for Windows component or pass -ClangTidy."; exit 1 }

# The vcvars environment gives clang-cl the MSVC, ATL and SDK include folders through INCLUDE.
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
foreach ($line in & cmd.exe /d /c "call `"$vcvars`" >nul 2>&1 && set") {
    if ($line -match '^(INCLUDE|EXTERNAL_INCLUDE)=(.*)$') { Set-Item "env:$($Matches[1])" $Matches[2] }
}
if (-not $env:INCLUDE) { Write-Host "FAIL run-tidy: $vcvars did not set INCLUDE"; exit 1 }
$wtl = Join-Path $RewsRepoDir 'third_party\wtl\include'

# The B-H2 parser list. A header parser is reached through its tool's .cpp files.
$parsers = @(
    @{ Tool = 'iconsext'; File = 'iconsext\ResourceScan.cpp' }
    @{ Tool = 'iconsext'; File = 'iconsext\IconSave.cpp' }
    @{ Tool = 'iconsext'; File = 'iconsext\Dialogs.h' }
    @{ Tool = 'PsLogList'; File = 'PsLogList\EventMessage.h' }
    @{ Tool = 'CredentialsFileView'; File = 'CredentialsFileView\CredFile.cpp' }
    @{ Tool = 'smsniff'; File = 'smsniff\Packet.cpp' }
    @{ Tool = 'ProductKeyScanner'; File = 'ProductKeyScanner\Decoder.cpp' }
    @{ Tool = 'PsGetSid'; File = 'PsGetSid\PsGetSid.cpp' }
    @{ Tool = 'PsKill'; File = 'PsKill\KillProcess.h' }
    @{ Tool = 'PsSuspend'; File = 'PsSuspend\SuspendEngine.h' }
    @{ Tool = 'PsShutdown'; File = 'PsShutdown\ServiceClient.h' }
)

function Get-ToolUnits([string]$name) {
    $proj = Join-Path $src "$name\$name.vcxproj"
    $xml = [xml](Get-Content $proj -Raw)
    @($xml.Project.ItemGroup.ClCompile | Where-Object { $_ -and $_.Include } | ForEach-Object { Join-Path $src "$name\$($_.Include)" })
}

function Get-CompileArgs([string]$name) {
    $proj = Join-Path $src "$name\$name.vcxproj"
    $x64 = (Get-Content $proj -Raw) -match 'ProjectConfiguration Include="[^"|]+\|x64"'
    $a = @('--driver-mode=cl', '/std:c++20', '/EHsc', '/DUNICODE', '/D_UNICODE', '/DNOMINMAX', '/DSTRICT',
        '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00', '/D_CRT_USE_BUILTIN_OFFSETOF', '-imsvc', $wtl)
    if (-not $x64) { $a += '--target=i686-pc-windows-msvc' }
    return $a
}

# Runs clang-tidy on one unit and returns its diagnostics as objects.
function Invoke-Tidy([string]$unit, [string]$name, [string]$headerFilter, [string]$extraChecks) {
    $ta = @("--config-file=$ConfigFile", '--quiet')
    if ($headerFilter) { $ta += "--header-filter=$headerFilter" }
    if ($extraChecks) { $ta += "--checks=$extraChecks" }
    $out = & $ClangTidy @ta $unit -- @(Get-CompileArgs $name) 2>&1 | ForEach-Object { "$_" }
    foreach ($l in $out) {
        if ($l -match '^(?<f>.+?):(?<l>\d+):(?<c>\d+): (?<sev>warning|error): (?<msg>.*?)(?: \[(?<chk>[^\]]+)\])?$') {
            [pscustomobject]@{ File = [IO.Path]::GetFullPath($Matches.f); Line = [int]$Matches.l; Severity = $Matches.sev; Message = $Matches.msg; Check = $(if ($Matches.chk) { $Matches.chk } else { 'compile' }) }
        }
    }
}

$diags = [Collections.Generic.List[object]]::new()
if ($Tool -or $Files.Count) {
    $units = if ($Tool) { Get-ToolUnits $Tool } else { $Files | ForEach-Object { Join-Path $RewsRepoDir $_ } }
    foreach ($u in $units) {
        $name = if ($Tool) { $Tool } else { Split-Path (Split-Path $u -Parent) -Leaf }
        Write-Host "tidy $([IO.Path]::GetRelativePath($RewsRepoDir, $u))"
        foreach ($d in Invoke-Tidy $u $name '' '') { $diags.Add($d) }
    }
}
else {
    foreach ($p in $parsers) {
        $target = [IO.Path]::GetFullPath((Join-Path $src $p.File))
        $units = if ($target.EndsWith('.cpp')) { @($target) } else { Get-ToolUnits $p.Tool }
        $filter = if ($target.EndsWith('.cpp')) { '^$' } else { [regex]::Escape($target) }
        Write-Host "tidy src\$($p.File)"
        foreach ($u in $units) {
            foreach ($d in Invoke-Tidy $u $p.Tool $filter 'cppcoreguidelines-pro-bounds-pointer-arithmetic' | Where-Object { $_.File -eq $target }) { $diags.Add($d) }
        }
    }
}

$unique = @($diags | Sort-Object File, Line, Check, Message -Unique)
foreach ($d in $unique) { Write-Host ('{0}:{1} {2} {3} [{4}]' -f [IO.Path]::GetRelativePath($RewsRepoDir, $d.File), $d.Line, $d.Severity, $d.Message, $d.Check) }
$unique | Group-Object Check | Sort-Object Count -Descending | ForEach-Object { Write-Host ("  {0,4} {1}" -f $_.Count, $_.Name) }
Write-Host "run-tidy: $($unique.Count) diagnostics"
exit [int]($unique.Count -ne 0)
