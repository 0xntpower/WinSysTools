# Process Explorer frame, for tests\gui\ui-loop.ps1. The rebuild pins light mode
# by design, so only its toolbar pixel is asserted. The original follows the
# system theme and reads 30,30,30 in dark mode, so the pixels are not compared.
# The frame starts at CW_USEDEFAULT, so the position is not compared either.
@{
    Cases = @(
        @{ Name = 'processexplorer'; Tool = 'ProcessExplorer'; Class = 'PROCEXPLORER'
            Configs = @('Release|x64'); Args = @('-accepteula'); ToolbarRgb = @(240, 240, 240)
            ConfigKeys = @('HKCU:\Software\Sysinternals\Process Explorer') }
    )
}
