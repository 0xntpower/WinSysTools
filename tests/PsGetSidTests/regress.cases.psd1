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
        # These print on stderr only. regress.ps1 counts the empty stdout of a run
        # that started as zero bytes (request G7 R3), so stderr and the exit code
        # carry the comparison.
        @{ Name = 'psgetsid-bad-sid'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'S-1-x') }
        @{ Name = 'psgetsid-unknown-account'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'NoSuchUser_zzz123') }
        @{ Name = 'psgetsid-missing-file'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '@missing.txt') }
        @{ Name = 'psgetsid-empty-file'; Tool = 'PsGetSid'; Orig = 'sysinternals\PsGetsid64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Files = @(@{ Name = 'empty.txt'; Kind = 'Text'; Content = ''; Encoding = 'ascii' })
            Args = @('-accepteula', '-nobanner', '@empty.txt') }
    )
}
