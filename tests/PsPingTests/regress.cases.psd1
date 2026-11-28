# PsPing regress cases (format in tests\regress.cases.psd1). The usage paths,
# plus ICMP pings to 127.0.0.1 with the times and the histogram rows masked by
# the PsPing rules below. TCP cases need a listener and are compared by hand
# (analysis\PsPing.md).
@{
    Normalize = @{
        PsPing = @(
            @{ Pattern = '\d+(\.\d+)?ms'; Replace = 'Tms' }
            @{ Pattern = '(?m)^\d+\.\d+\t\d+'; Replace = '<bound>\t<count>' }
            @{ Pattern = '(?m)^#INF\t\d+'; Replace = '#INF\t<count>' }
        )
    }

    Cases = @(
        @{ Name = 'psping-usage'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', '-?') }
        @{ Name = 'psping-bad-switch'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-x') }
        @{ Name = 'psping-h-ipv4-as-buckets'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-n', '2', '-h', '127.0.0.1') }

        # G8-2, the -h spec rule of sub_140009630 and sub_140009B60 (2026-11-22).
        # A spec is digits, dots and commas only. One value below 1 is usage.
        @{ Name = 'psping-h-zero'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-n', '2', '-h', '0.5', '127.0.0.1') }
        @{ Name = 'psping-h-not-a-spec'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-n', '2', '-h', '5x') }
        @{ Name = 'psping-h-comma-only'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', '-n', '3', '-h', ',', '127.0.0.1') }
        @{ Name = 'psping-h-dotted-list'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', '-n', '3', '-h', '1.5.5,2', '127.0.0.1') }
        @{ Name = 'psping-h-count'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-n', '3', '-h', '4', '127.0.0.1') }

        # The argument right after the destination is skipped, so a switch there
        # is lost and the value behind it is a second destination (usage).
        @{ Name = 'psping-dest-then-switch'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '127.0.0.1', '-n', '2') }
        @{ Name = 'psping-dest-skips-h'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-n', '3', '127.0.0.1', '-h') }
    )
}
