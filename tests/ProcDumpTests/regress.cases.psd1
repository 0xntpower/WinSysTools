# ProcDump regress cases (format in tests\regress.cases.psd1). Machine-independent
# ones only: usage and a PID that does not exist. The dump cases need a throwaway
# target and live in integration.ps1. An unknown switch is not a case: the
# original takes it as a process name, the recreation prints usage (analysis
# note, Deviations).
@{
    Normalize = @{
        # The usage text names procdump.exe, which the built-in rule turns into <exe>
        # on the rebuild side only, because its file name is ProcDump.exe.
        ProcDump = @(@{ Pattern = '(?i)\bprocdump\.exe\b'; Replace = '<exe>' })
    }

    Cases = @(
        @{ Name = 'procdump-usage'; Tool = 'ProcDump'; Orig = 'sysinternals\procdump64.exe'
            Args = @('-nobanner', '-?') }
        @{ Name = 'procdump-no-args'; Tool = 'ProcDump'; Orig = 'sysinternals\procdump64.exe'
            Args = @('-nobanner', '-accepteula') }
        @{ Name = 'procdump-not-found'; Tool = 'ProcDump'; Orig = 'sysinternals\procdump64.exe'
            Args = @('-nobanner', '-accepteula', '-mm', '999999') }
    )
}
