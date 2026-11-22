# AdInsight frame for tests\gui\ui-loop.ps1, rebuild only, with its settings key
# cleared for the run. The original is left out: with capture on it installs a
# desktop-wide hook into every process on the desktop, which this loop must not
# do even on the hidden desktop. Measured by hand on 2026-11-22 against the
# previous rebuild: same 1920x1023 frame and a 240,240,240 toolbar.
@{
    Cases = @(
        @{ Name = 'adinsight'; Tool = 'AdInsight'; Class = 'ADInsightWClass'
            Configs = @('Release|x64'); Args = @('-accepteula'); ToolbarRgb = @(240, 240, 240)
            ConfigKeys = @('HKCU:\Software\Sysinternals\ADInsight') }
    )
}
