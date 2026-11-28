# PsShutdown regress cases. Every case is one the parser rejects, so both the
# original and the rebuild print the usage and the reason table and exit before
# any target is touched (PsShutdownTests checks the same arguments fail to parse).
# Nothing here shuts down, reboots, locks, logs off or suspends. The squatter and
# planted-DLL cases belong in the WinLab VM.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psshutdown-noargs'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'psshutdown-help'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'psshutdown-bad-switch'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-z') }
        @{ Name = 'psshutdown-two-actions'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-r', '-s') }
        @{ Name = 'psshutdown-lock-with-countdown'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-l', '-t', '10') }
        @{ Name = 'psshutdown-bad-reason'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-e', 'x:1:1', '-r') }
        @{ Name = 'psshutdown-reason-with-lock'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-e', 'u:1:1', '-l') }
        @{ Name = 'psshutdown-t-without-value'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-r', '-t') }
        @{ Name = 'psshutdown-two-computers'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-r', '\\a', '\\b') }
        @{ Name = 'psshutdown-stray-word'; Tool = 'PsShutdown'; Orig = 'sysinternals\psshutdown64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-r', 'foo') }
    )
}
