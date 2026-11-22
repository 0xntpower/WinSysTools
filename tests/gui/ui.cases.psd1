# GUI geometry and toolbar cases for tests\gui\ui-loop.ps1. The format is in
# the header of ui-loop.ps1. A group adds its frames in
# tests\<Tool>Tests\ui.cases.psd1.
@{
    Cases = @(
        # comctl32 v6 frame: the toolbar empty area must read 240,240,240 in dark mode.
        @{ Name = 'officeins'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'; Class = 'OfficeIns'
            Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240); CompareXY = $true }

        # Classic controls, no v6 manifest. Settings live in the registry. Measured
        # 2026-11-22: the original's toolbar empty area reads 240,240,240 and the
        # rebuild's 255,255,255, so this case fails until G3 matches the original
        # or records the difference (analysis\MIMEView.md says 255 is the original look).
        @{ Name = 'mimeview'; Tool = 'MIMEView'; Orig = 'mimeview\MIMEView.exe'
            Configs = @('Release|Win32'); CompareXY = $true; ConfigKeys = @('HKCU:\Software\NirSoft\MIMEView', 'HKCU:\Software\0xntpower\MIMEView') }
    )
}
