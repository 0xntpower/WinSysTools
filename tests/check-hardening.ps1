# Checks the exploit mitigations of every built binary under -Path with dumpbin.
# The configuration comes from the folder path (a Debug or Release segment, as
# in x64\Release\ or PsList_x64_Release\), the platform from the PE header.
#
#   all configurations  Dynamic base, NX compatible, CET compatible,
#                       0800 Dependent Load Flag, and on x64 high-entropy VA
#   Release adds        Control Flow Guard, and on x64 the EH continuation table
#
# Debug keeps /ZI, which cl rejects with /guard:cf, so Debug is not asked for CFG.
# Exit code 1 when any binary misses a mitigation or when nothing was found.
param(
    [string]$Path = (Join-Path $env:TEMP 'rews-build\out')
)
$ErrorActionPreference = 'Stop'

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$dumpbin = & $vswhere -latest -version '[17.14,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 `
    -find 'VC\Tools\MSVC\**\bin\Hostx64\x64\dumpbin.exe' | Select-Object -First 1
if (-not $dumpbin) { throw 'dumpbin.exe not found. Install the VS 2022 17.14 C++ x64 tools.' }

$root = (Resolve-Path $Path).Path
$files = @(Get-ChildItem $root -Recurse -File -Include *.exe, *.dll)
if ($files.Count -eq 0) { Write-Host "hardening: no binaries under $root"; exit 1 }

$bad = 0
$checked = 0
foreach ($f in $files) {
    $rel = $f.FullName.Substring($root.Length)
    $cfg = if ($rel -match '(?i)(^|[\\_])Release([\\_]|$)') { 'Release' } elseif ($rel -match '(?i)(^|[\\_])Debug([\\_]|$)') { 'Debug' } else { '' }
    if (-not $cfg) { Write-Host "SKIP $rel (no Debug or Release folder in the path)"; continue }

    $text = (& $dumpbin /nologo /headers /loadconfig $f.FullName) -join "`n"
    $x64 = $text -match '8664 machine \(x64\)'
    $need = @('Dynamic base', 'NX compatible', 'CET compatible', '0800 Dependent Load Flag')
    if ($x64) { $need += 'High Entropy Virtual Addresses' }
    if ($cfg -eq 'Release') {
        $need += 'Control Flow Guard'
        if ($x64) { $need += 'EH Continuation table present' }
    }
    $missing = @($need | Where-Object { $text -notmatch [regex]::Escape($_) })
    $checked++
    if ($missing.Count) { Write-Host "FAIL $rel ($cfg): missing $($missing -join ', ')"; $bad++ }
}

if ($bad) { Write-Host "hardening: $bad of $checked binaries miss a mitigation"; exit 1 }
Write-Host "hardening: $checked binaries clean"
