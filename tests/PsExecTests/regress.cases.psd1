# PsExec regress cases. Usage paths only, so neither binary starts a process:
# the local launch opens a new console, which this lane must not do. The -l -h
# message and the @file failures print on stderr only (request G7 R3) and were
# compared with the original by hand, see analysis\PsExec.md.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psexec-noargs'; Tool = 'PsExec'; Orig = 'sysinternals\PsExec64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'psexec-help'; Tool = 'PsExec'; Orig = 'sysinternals\PsExec64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'psexec-bad-switch'; Tool = 'PsExec'; Orig = 'sysinternals\PsExec64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-zz') }
        @{ Name = 'psexec-p-without-u'; Tool = 'PsExec'; Orig = 'sysinternals\PsExec64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-p', 'x', 'cmd') }
        @{ Name = 'psexec-f-without-c'; Tool = 'PsExec'; Orig = 'sysinternals\PsExec64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-f', 'cmd') }
    )
}
