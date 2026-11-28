# LoadOrder regress cases (format in tests\regress.cases.psd1). Both sides read the
# same Services key on this machine, back to back. The rebuild exe is
# LoadOrdC64.exe. The banner goes to stdout on a pipe, so the two credit lines are
# dropped on both sides for the banner case.
@{
    Normalize = @{
        LoadOrder = @(
            @{ Pattern = '(?m)^(Copyright \(C\) .*Mark Russinovich|Sysinternals - www\.sysinternals\.com|Independent source-accurate recreation of LoadOrder.*|Author: 0xntpower)\r?\n'; Replace = '' }
        )
    }

    Cases = @(
        @{ Name = 'loadorder-table'; Tool = 'LoadOrder'; Exe = 'LoadOrdC64.exe'; Orig = 'sysinternals\LoadOrdC64.exe'
            Args = @('-nobanner', '-accepteula') }
        @{ Name = 'loadorder-banner'; Tool = 'LoadOrder'; Exe = 'LoadOrdC64.exe'; Orig = 'sysinternals\LoadOrdC64.exe'
            Args = @('-accepteula') }
    )
}
