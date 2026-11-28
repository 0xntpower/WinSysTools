# PsService regress cases (format in tests\regress.cases.psd1). Read-only only:
# the EventLog service's configuration and security and a name no service has.
# Nothing is started, stopped or changed. The failure cases differ in exit code
# on purpose (the rebuild exits 1, the original 0, analysis note S-L46), so they
# compare the text only.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psservice-config-eventlog'; Tool = 'PsService'; Orig = 'sysinternals\PsService64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', 'config', 'EventLog') }
        @{ Name = 'psservice-query-eventlog'; Tool = 'PsService'; Orig = 'sysinternals\PsService64.exe'
            Args = @('-nobanner', '-accepteula', 'query', 'EventLog') }
        @{ Name = 'psservice-security-eventlog'; Tool = 'PsService'; Orig = 'sysinternals\PsService64.exe'
            Args = @('-nobanner', '-accepteula', 'security', 'EventLog') }
        @{ Name = 'psservice-query-missing'; Tool = 'PsService'; Orig = 'sysinternals\PsService64.exe'
            Args = @('-nobanner', '-accepteula', 'query', 'NoSuchSvcXYZ'); IgnoreExit = $true }
        @{ Name = 'psservice-config-missing'; Tool = 'PsService'; Orig = 'sysinternals\PsService64.exe'
            Args = @('-nobanner', '-accepteula', 'config', 'NoSuchSvcXYZ'); IgnoreExit = $true }
    )
}
