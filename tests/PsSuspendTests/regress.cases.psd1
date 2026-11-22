# PsSuspend regress cases. Machine-independent: usage, bad switch, a PID and a
# name that do not exist. Nothing here suspends a process.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'pssuspend-noargs'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'pssuspend-help'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'pssuspend-bad-switch'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-x') }
        @{ Name = 'pssuspend-no-such-pid'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '999999') }
        @{ Name = 'pssuspend-resume-no-such-pid'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-r', '999999') }
        @{ Name = 'pssuspend-no-such-name'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'rews-no-such-proc-7d1f') }
        @{ Name = 'pssuspend-p-without-u'; Tool = 'PsSuspend'; Orig = 'sysinternals\pssuspend64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-p', 'x', '999999') }
    )
}
