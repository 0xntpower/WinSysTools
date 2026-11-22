# PsPing regress cases (format in tests\regress.cases.psd1). Usage paths only:
# every ping prints run-dependent times, so the ping cases are compared by hand
# with the times masked (analysis\PsPing.md).
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psping-usage'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-nobanner', '-accepteula', '-?') }
        @{ Name = 'psping-bad-switch'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-x') }
        @{ Name = 'psping-h-ipv4-as-buckets'; Tool = 'PsPing'; Orig = 'sysinternals\psping64.exe'
            Args = @('-nobanner', '-accepteula', '-n', '2', '-h', '127.0.0.1') }
    )
}
