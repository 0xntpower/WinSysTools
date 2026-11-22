# ADExplorer frame for tests\gui\ui-loop.ps1, original against rebuild. With
# the config cleared both open at the original's default placement: the
# SM_CXFULLSCREEN by SM_CYFULLSCREEN rectangle shrunk by 0.166 of each side,
# shown normal (sub_14001B780 at 0x14001DE0F). That is 1712x915 at 424,227 on
# a 2560x1440 screen with a bottom taskbar. G2-N1, closed 2026-11-22 by F3a.
# Settings live in the original's registry key, exported, cleared for the run
# and imported back.
@{
    Cases = @(
        @{ Name = 'adexplorer'; Tool = 'ADExplorer'; Orig = 'sysinternals\ADExplorer64.exe'
            Class = 'Active Directory Explorer Main'
            Configs = @('Release|x64'); Args = @('-noconnectprompt'); ToolbarRgb = @(240, 240, 240); CompareXY = $true
            ConfigKeys = @('HKCU:\Software\MSDART\Active Directory Explorer') }
    )
}
