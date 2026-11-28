# GUI geometry and toolbar cases for tests\gui\ui-loop.ps1. The format is in
# the header of ui-loop.ps1. A group adds its frames in
# tests\<Tool>Tests\ui.cases.psd1. MIMEView's frame moved to the mimeview-toolbar
# case in tests\MIMEViewTests\ui.cases.psd1, which checks both platforms.
@{
    Cases = @(
        # comctl32 v6 frame: the toolbar empty area must read 240,240,240 in dark mode.
        @{ Name = 'officeins'; Tool = 'OfficeIns'; Orig = 'officeins-x64\OfficeIns.exe'; Class = 'OfficeIns'
            Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240); CompareXY = $true }
    )
}
