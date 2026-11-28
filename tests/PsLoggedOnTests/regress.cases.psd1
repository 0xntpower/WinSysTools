# PsLoggedOn regress cases. Usage paths only. The listing cases print the real
# accounts logged on to this computer, and a user search walks every server in
# the domain or workgroup, so neither belongs in an automatic lane. Both were
# compared with the original by hand, see analysis\PsLoggedOn.md.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psloggedon-help'; Tool = 'PsLoggedOn'; Orig = 'sysinternals\PsLoggedon64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'psloggedon-too-many-args'; Tool = 'PsLoggedOn'; Orig = 'sysinternals\PsLoggedon64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-l', '-x', 'a', 'b') }
        @{ Name = 'psloggedon-two-computers'; Tool = 'PsLoggedOn'; Orig = 'sysinternals\PsLoggedon64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '\\a', '\\b') }
    )
}
