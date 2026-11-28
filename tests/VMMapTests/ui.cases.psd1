# VMMap frame, for tests\gui\ui-loop.ps1. No toolbar. With the config cleared
# both sides open centred on the work area at 584 by 640 at 96 DPI: the
# original's MAIN_WINDOW template (376 by 355 dialog units, MS Shell Dlg 8,
# WS_EX_WINDOWEDGE and WS_EX_CLIENTEDGE) gives a 564 by 577 client inside a
# 2 pixel client edge. The rebuild used to leave the client edge out and open
# 4 pixels smaller each way (G1-3, closed 2026-11-22 by F3a).
@{
    Cases = @(
        @{ Name = 'vmmap'; Tool = 'VMMap'; Orig = 'sysinternals\vmmap64.exe'; Class = 'VmMapClass'
            Configs = @('Release|x64'); Args = @('-accepteula'); CompareXY = $true
            ConfigKeys = @('HKCU:\Software\Sysinternals\VMMap') }
    )
}
