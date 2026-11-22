# ShadowCopyView integration: a VssApi.dll planted beside the exe and in its
# current folder must not load (T-H3 for S-H3). The tool needs administrator
# rights, so the case runs only with -Elevated, through the elevated launcher.
param([string]$Root = (Join-Path $env:TEMP 'rews-tests'), [switch]$Elevated)
if (-not $Elevated) { Write-Host 'SKIP ShadowCopyView planted VssApi.dll: needs -Elevated'; exit 0 }
& (Join-Path $PSScriptRoot '..\integration\DllPlant\dll-plant.ps1') -Tool ShadowCopyView -DllName VssApi.dll `
    -ToolArgs '/scomma', '{case}\out.csv' -Root $Root -Elevated
exit $LASTEXITCODE
