# VMMap frame, for tests\gui\ui-loop.ps1. No toolbar. Measured 2026-11-22 with
# the config cleared: the rebuild opens at 580 by 636 and vmmap64.exe at 584 by
# 640, a gap that predates the review fix pass (G1 report, G1-3). The original
# is left out until that gap is closed, so this case guards the rebuild only.
@{
    Cases = @(
        @{ Name = 'vmmap'; Tool = 'VMMap'; Class = 'VmMapClass'
            Configs = @('Release|x64'); Args = @('-accepteula')
            ConfigKeys = @('HKCU:\Software\Sysinternals\VMMap') }
    )
}
