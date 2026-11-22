# PsLogList regress cases (format in tests\regress.cases.psd1). Machine-independent
# ones only. The seeded record comparisons need event log writes and live in
# integration.ps1.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psloglist-usage'; Tool = 'PsLogList'; Orig = 'sysinternals\psloglist64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', '-?') }
        @{ Name = 'psloglist-badarg'; Tool = 'PsLogList'; Orig = 'sysinternals\psloglist64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', '-y') }
        @{ Name = 'psloglist-t-without-s'; Tool = 'PsLogList'; Orig = 'sysinternals\psloglist64.exe'
            Args = @('-nobanner', '-accepteula', '-t', ',', 'System') }
        # The original exits 2 when the log's registry key is missing, the rebuild 1
        # (analysis\PsLogList.md, Deviations 4). The text is the same.
        @{ Name = 'psloglist-nolog'; Tool = 'PsLogList'; Orig = 'sysinternals\psloglist64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', 'NoSuchLogXYZ'); IgnoreExit = $true }
    )
}
