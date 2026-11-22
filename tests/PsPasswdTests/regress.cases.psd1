# PsPasswd regress cases. Usage paths only, so no password call is made. The
# error paths (an account that does not exist, a domain with no controller, the
# @file failures) print on stderr only (request G7 R3) and were compared with the
# original by hand, see analysis\PsPasswd.md. No case changes a password.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'pspasswd-noargs'; Tool = 'PsPasswd'; Orig = 'sysinternals\pspasswd64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'pspasswd-help'; Tool = 'PsPasswd'; Orig = 'sysinternals\pspasswd64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'pspasswd-bad-switch'; Tool = 'PsPasswd'; Orig = 'sysinternals\pspasswd64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-x', 'a') }
        @{ Name = 'pspasswd-p-without-u'; Tool = 'PsPasswd'; Orig = 'sysinternals\pspasswd64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-p', 'x', 'a') }
        @{ Name = 'pspasswd-u-without-computer'; Tool = 'PsPasswd'; Orig = 'sysinternals\pspasswd64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-u', 'x', 'a') }
        @{ Name = 'pspasswd-domain-with-computer'; Tool = 'PsPasswd'; Orig = 'sysinternals\pspasswd64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '\\h', 'd\a') }
    )
}
