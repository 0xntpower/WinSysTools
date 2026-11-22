# PsInfo regress cases. Field filters that leave out the uptime line, so the
# output does not depend on the clock. The local cases are Release x64 only:
# the Win32 rebuild reads Kernel version from the 32-bit registry view, as the
# original's 32-bit build does, so it differs from PsInfo64.exe there.
# stderr is compared: the progress line and its wipe match the original since
# 2026-11-22 (analysis\PsInfo.md).
# The usage cases are left out on purpose: the original reprints the banner
# inside its usage even under -nobanner (deviation 4 in the note).
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psinfo-filter-kernel'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64')
            Args = @('-accepteula', '-nobanner', 'kernel') }
        @{ Name = 'psinfo-filter-processor'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64')
            Args = @('-accepteula', '-nobanner', 'processor') }
        @{ Name = 'psinfo-filter-version-csv-tab'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64')
            Args = @('-accepteula', '-nobanner', '-c', '-t', '\t', 'version') }
        @{ Name = 'psinfo-filter-system-root'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64')
            Args = @('-accepteula', '-nobanner', 'system root') }
        # A remote name under the reserved .invalid domain, so the connect fails
        # the same way on both sides: the connect progress, the remote registry
        # error, the wipe and the "Could not connect" error, with and without -c.
        @{ Name = 'psinfo-remote-unreachable'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '\\rews-nosuchhost.invalid', 'kernel') }
        @{ Name = 'psinfo-remote-unreachable-csv'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula', '-nobanner', '-c', '\\rews-nosuchhost.invalid', 'kernel') }
    )
}
