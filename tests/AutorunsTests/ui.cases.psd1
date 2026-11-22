# Autoruns frame, for tests\gui\ui-loop.ps1. The original is an MFC frame with a
# generated class name and its theme follows the system, so only the rebuild is
# measured: 1000 by 620 centred on the work area with the config cleared, and
# the toolbar empty area light in dark mode.
@{
    Cases = @(
        @{ Name = 'autoruns'; Tool = 'Autoruns'; Class = 'AutorunsClass'
            Configs = @('Release|x64'); Args = @('-accepteula'); ToolbarRgb = @(240, 240, 240)
            ConfigKeys = @('HKCU:\Software\Sysinternals\Autoruns') }
    )
}
