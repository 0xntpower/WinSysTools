# NTFSInfo regress cases (format in tests\regress.cases.psd1). Unelevated: opening
# a volume needs admin, so the C: case is the access-denied path. The report
# itself needs an elevated run and is compared by hand (analysis\NTFSInfo.md).
@{
    Normalize = @{
    }

    Cases = @(
        @{ Name = 'ntfsinfo-usage'; Tool = 'NTFSInfo'; Exe = 'ntfsinfo64.exe'; Orig = 'sysinternals\ntfsinfo64.exe'
            Args = @('-accepteula', '-nobanner') }
        @{ Name = 'ntfsinfo-help'; Tool = 'NTFSInfo'; Exe = 'ntfsinfo64.exe'; Orig = 'sysinternals\ntfsinfo64.exe'
            Args = @('-accepteula', '-nobanner', '-?') }
        @{ Name = 'ntfsinfo-illegal-drive'; Tool = 'NTFSInfo'; Exe = 'ntfsinfo64.exe'; Orig = 'sysinternals\ntfsinfo64.exe'
            Args = @('-accepteula', '-nobanner', '1') }
        @{ Name = 'ntfsinfo-c-unelevated'; Tool = 'NTFSInfo'; Exe = 'ntfsinfo64.exe'; Orig = 'sysinternals\ntfsinfo64.exe'
            Args = @('-accepteula', '-nobanner', 'C') }
    )
}
