# PsFile regress cases. Usage paths and the listing, which a standard user gets
# as access denied. No case closes a file: a close by id acts on another
# session's open file when the id exists.
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psfile-help'; Tool = 'PsFile'; Orig = 'sysinternals\psfile64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'psfile-bad-switch'; Tool = 'PsFile'; Orig = 'sysinternals\psfile64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-z') }
        @{ Name = 'psfile-p-without-u'; Tool = 'PsFile'; Orig = 'sysinternals\psfile64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-p', 'x') }
        @{ Name = 'psfile-list'; Tool = 'PsFile'; Orig = 'sysinternals\psfile64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'psfile-path-filter'; Tool = 'PsFile'; Orig = 'sysinternals\psfile64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', 'C:\rews-no-such-path-7d1f') }
    )
}
