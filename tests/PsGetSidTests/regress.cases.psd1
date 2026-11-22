# PsGetSid regress cases. Local only: usage, a bad switch, the machine SID,
# well-known accounts and SIDs, a malformed SID, an unknown account, and the
# @file failures. No case names a remote computer, because the original would
# try to deploy its GETSIDSV helper there.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psgetsid-help'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'psgetsid-bad-switch'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-x') }
        @{ Name = 'psgetsid-machine'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'psgetsid-system'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'SYSTEM') }
        @{ Name = 'psgetsid-administrators-sid'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'S-1-5-32-544') }
        # The bad SID, unknown account, missing @file and empty @file cases print on
        # stderr only, and regress.ps1 counts a run with no stdout as missing output
        # (request G7 R3). They were compared with the original by hand on
        # 2026-11-22, see analysis\PsGetSid.md.
    )
}
