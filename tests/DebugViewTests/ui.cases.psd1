# DebugView frame for tests\gui\ui-loop.ps1, rebuild only. The rebuild keeps its
# settings as named values under HKCU\Software\Sysinternals\DbgView, next to the
# original's own Settings blob, which the rebuild never reads. Clearing that key
# would also clear the original's settings, so the case runs with the key as it
# is, and the rebuild's named values are absent unless a rebuild run saved them.
@{
    Cases = @(
        @{ Name = 'debugview'; Tool = 'DebugView'; Class = 'dbgviewClass'
            Configs = @('Release|x64', 'Release|Win32'); Args = @('-accepteula'); ToolbarRgb = @(240, 240, 240) }
    )
}
