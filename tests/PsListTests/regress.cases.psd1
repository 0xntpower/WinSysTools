# PsList regress cases (format in tests\regress.cases.psd1). Machine-independent
# ones: usage, a bad switch and the two not-found paths. A live listing changes
# between the two runs (times, counts, ids), so it is compared by hand with the
# digits masked (analysis\PsList.md).
@{
    Normalize = @{
        # The original prints its banner on the usage path even under -nobanner, so
        # the two credit lines are dropped on both sides.
        PsList = @(
            @{ Pattern = '(?m)^(Copyright \(C\) .*Mark Russinovich|Sysinternals - www\.sysinternals\.com|Independent source-accurate recreation of PsList.*|Author: 0xntpower)\r?\n'; Replace = '' }
        )
    }

    Cases = @(
        @{ Name = 'pslist-usage'; Tool = 'PsList'; Orig = 'sysinternals\pslist64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-?') }
        @{ Name = 'pslist-bad-switch'; Tool = 'PsList'; Orig = 'sysinternals\pslist64.exe'
            Args = @('-accepteula', '-nobanner', '-z') }
        @{ Name = 'pslist-pid-not-found'; Tool = 'PsList'; Orig = 'sysinternals\pslist64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '999999') }
        @{ Name = 'pslist-name-not-found'; Tool = 'PsList'; Orig = 'sysinternals\pslist64.exe'
            Args = @('-accepteula', '-nobanner', 'nosuchproc-rews') }
    )
}
