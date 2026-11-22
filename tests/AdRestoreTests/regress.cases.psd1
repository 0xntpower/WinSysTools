# AdRestore regress cases (format in tests\regress.cases.psd1). This box is not
# domain joined, so every case is the zero-result path or usage: framing, not
# the directory data. AdRestore has no -nobanner, so the banner lines that carry
# the recreation credit are dropped on both sides.
@{
    Normalize = @{
        AdRestore = @(
            @{ Pattern = '(?m)^(by Mark Russinovich|Sysinternals - www\.sysinternals\.com|Independent source-accurate recreation of AdRestore.*|Author: 0xntpower)\r?\n'; Replace = '' }
        )
    }

    Cases = @(
        @{ Name = 'adrestore-all'; Tool = 'AdRestore'; Orig = 'sysinternals\adrestore64.exe'
            Configs = @('Release|x64', 'Release|Win32')
            Args = @('-accepteula') }
        @{ Name = 'adrestore-filter-parens'; Tool = 'AdRestore'; Orig = 'sysinternals\adrestore64.exe'
            Args = @('-accepteula', 'a(b)c\d*e') }
        @{ Name = 'adrestore-bad-switch'; Tool = 'AdRestore'; Orig = 'sysinternals\adrestore64.exe'
            Args = @('-accepteula', '-x') }
        @{ Name = 'adrestore-two-filters'; Tool = 'AdRestore'; Orig = 'sysinternals\adrestore64.exe'
            Args = @('-accepteula', 'a', 'b') }
    )
}
