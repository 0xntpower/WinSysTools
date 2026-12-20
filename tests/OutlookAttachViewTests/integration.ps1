# OutlookAttachView planted-DLL case (T-H3). The /scomma path loads mapi32.dll by
# bare name in ScanMailbox. A marker mapi32.dll beside a copy of the tool and in its
# current folder must not load: HardenDllSearch limits the search to System32.
# With no Outlook profile the scan ends at MAPILogonEx without a dialog, as long as
# a mail client is registered. With none (a CI runner) the Windows mapi32.dll stub
# shows "There is no email program associated" instead, so the case is skipped.
param(
    [string]$Root = (Join-Path $env:TEMP 'rews-tests'),
    [switch]$Elevated
)
$ErrorActionPreference = 'Stop'
$client = foreach ($hive in 'HKCU:', 'HKLM:') { (Get-ItemProperty "$hive\Software\Clients\Mail" -ErrorAction SilentlyContinue).'(default)' }
if (-not ($client | Where-Object { $_ })) {
    Write-Host 'SKIP OutlookAttachView planted mapi32.dll: no mail client is registered under Software\Clients\Mail, so the mapi32.dll stub would show its box'
    exit 0
}
$plant = Join-Path $PSScriptRoot '..\integration\DllPlant\dll-plant.ps1'
& $plant -Tool OutlookAttachView -DllName mapi32.dll -ToolArgs '/scomma', '{case}\out.csv' -Root $Root
if ($LASTEXITCODE -ne 0) { exit 1 }
exit 0
