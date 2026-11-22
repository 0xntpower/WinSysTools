# LiveKd regress cases (format in tests\regress.cases.psd1). Unelevated only:
# LiveKd stops at its elevation check before parsing, so neither side takes a
# dump or looks for a debugger. Never run these elevated on a machine with the
# Debugging Tools installed. LiveKd has no -nobanner, so the two banner lines
# that carry the recreation credit are dropped on both sides.
@{
    Normalize = @{
        LiveKd = @(
            @{ Pattern = '(?m)^(Sysinternals - www\.sysinternals\.com|Copyright \(C\) .*|Independent source-accurate recreation of LiveKd.*|Author: 0xntpower)\r?\n'; Replace = '' }
        )
    }

    Cases = @(
        @{ Name = 'livekd-unelevated'; Tool = 'LiveKd'; Orig = 'sysinternals\livekd64.exe'
            Args = @('-accepteula') }
        @{ Name = 'livekd-unelevated-q'; Tool = 'LiveKd'; Orig = 'sysinternals\livekd64.exe'
            Args = @('-accepteula', '-?') }
        @{ Name = 'livekd-unelevated-o'; Tool = 'LiveKd'; Orig = 'sysinternals\livekd64.exe'
            Args = @('-accepteula', '-o', '{work}\x.dmp') }
    )
}
