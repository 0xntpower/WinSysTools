# WinObj frame for tests\gui\ui-loop.ps1, rebuild only. The original's compact
# toolbar sits in a white rebar band and reads 255,255,255, while the rebuild's
# reads the button face, so the two pixels never match (analysis\WinObj.md,
# Validation). Its window class is also a generated ATL name. The original was
# compared by hand on 2026-11-22: same 1920x1023 default frame, and the same
# 900x700 frame at 200,150 from one seeded WinObj.ini. Both keep their settings
# in that file, which the loop moves aside for the run (ConfigFiles).
@{
    Cases = @(
        @{ Name = 'winobj'; Tool = 'WinObj'; Class = 'WinObj'
            Configs = @('Release|x64'); Args = @('/accepteula'); ToolbarRgb = @(240, 240, 240)
            ConfigFiles = @('%LOCALAPPDATA%\Sysinternals\WinObj.ini') }
    )
}
