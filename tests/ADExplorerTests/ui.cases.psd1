# ADExplorer frame for tests\gui\ui-loop.ps1, rebuild only. With the config
# cleared the original opens at about the central two thirds of the work area
# (1712x915 on a 2560x1440 screen) and the rebuild at 372x340, a first-launch
# size difference recorded as finding G2-N1 in .full-review\fix-reports\G2.md.
# With one seeded MSDART key both open at the same placement (checked by hand
# on 2026-11-22). Settings live in the original's registry key, cleared here.
@{
    Cases = @(
        @{ Name = 'adexplorer'; Tool = 'ADExplorer'; Class = 'Active Directory Explorer Main'
            Configs = @('Release|x64'); Args = @('-noconnectprompt'); ToolbarRgb = @(240, 240, 240)
            ConfigKeys = @('HKCU:\Software\MSDART\Active Directory Explorer') }
    )
}
