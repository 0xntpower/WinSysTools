# PsInfo regress cases. Field filters that leave out the uptime line, so the
# output does not depend on the clock. Release x64 only: the Win32 rebuild reads
# the 32-bit registry view, whose ProductName differs from the 64-bit one.
# IgnoreStdErr because the original ends its "Querying information" progress
# line with one more CRLF than the rebuild (recorded in analysis\PsInfo.md).
# The usage cases are left out on purpose: the original reprints the banner
# inside its usage even under -nobanner (deviation 4 in the note).
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'psinfo-filter-kernel'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64'); IgnoreStdErr = $true
            Args = @('-accepteula', '-nobanner', 'kernel') }
        @{ Name = 'psinfo-filter-processor'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64'); IgnoreStdErr = $true
            Args = @('-accepteula', '-nobanner', 'processor') }
        @{ Name = 'psinfo-filter-version-csv-tab'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64'); IgnoreStdErr = $true
            Args = @('-accepteula', '-nobanner', '-c', '-t', '\t', 'version') }
        @{ Name = 'psinfo-filter-system-root'; Tool = 'PsInfo'; Orig = 'sysinternals\PsInfo64.exe'
            Configs = @('Release|x64'); IgnoreStdErr = $true
            Args = @('-accepteula', '-nobanner', 'system root') }
    )
}
