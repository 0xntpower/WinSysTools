# OutlookAttachView planted-DLL case (T-H3). The /scomma path loads mapi32.dll by
# bare name in ScanMailbox. A marker mapi32.dll beside a copy of the tool and in its
# current folder must not load: HardenDllSearch limits the search to System32.
# With no Outlook profile the scan ends at MAPILogonEx without a dialog, so the run
# needs nothing but a mapi32.dll in System32 (the Windows stub, or Outlook's).
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
$plant = Join-Path $PSScriptRoot '..\integration\DllPlant\dll-plant.ps1'
& $plant -Tool OutlookAttachView -DllName mapi32.dll -ToolArgs '/scomma', '{case}\out.csv' -Root $Root
if ($LASTEXITCODE -ne 0) { exit 1 }
exit 0
