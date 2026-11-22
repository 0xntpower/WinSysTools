# PreviousFilesRecovery integration: a VssApi.dll planted beside the exe and in
# its current folder must not load (T-H3 for S-H3). The scan only asks VSS for
# shadow copies once it has a base folder, so the case passes a .cfg that names
# one. The tool needs administrator rights, so the case runs only with
# -Elevated, through the elevated launcher.
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
if (-not $Elevated) { Write-Host 'SKIP PreviousFilesRecovery planted VssApi.dll: needs -Elevated'; exit 0 }
$cfgDir = Join-Path $PSScriptRoot '..\out'
New-Item -ItemType Directory -Force $cfgDir | Out-Null
$cfg = Join-Path $cfgDir 'pfr-plant.cfg'
[IO.File]::WriteAllText($cfg, "[General]`r`nBaseFolder=C:\Windows\System32\drivers\etc`r`nSubfoldersDepth=1`r`n")
try {
    & (Join-Path $PSScriptRoot '..\integration\DllPlant\dll-plant.ps1') -Tool PreviousFilesRecovery -DllName VssApi.dll `
        -ToolArgs '/cfg', $cfg, '/scomma', '{case}\out.csv' -Root $Root -Elevated
    $rc = $LASTEXITCODE
}
finally { Remove-Item $cfg -ErrorAction SilentlyContinue }
exit $rc
