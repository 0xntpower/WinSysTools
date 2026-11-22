# PsKill regress cases. Machine-independent: usage, bad switch, a PID and a name
# that do not exist. Nothing here kills a process. Live kills of the test's own
# children are compared with the original in integration.ps1.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'pskill-noargs'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'pskill-help'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'pskill-bad-switch'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-x') }
        @{ Name = 'pskill-two-targets'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '999999', '999998') }
        @{ Name = 'pskill-p-without-u'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-p', 'x', '999999') }
        @{ Name = 'pskill-no-such-pid'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '999999') }
        @{ Name = 'pskill-no-such-name'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'rews-no-such-proc-7d1f') }
        @{ Name = 'pskill-tree-no-such-pid'; Tool = 'PsKill'; Orig = 'sysinternals\pskill64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-t', '999999') }
    )
}
