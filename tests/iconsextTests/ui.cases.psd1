# iconsext frame: geometry with the config cleared and the toolbar empty area.
# The tool keeps iconsext.cfg beside its exe, and ui-loop runs each side from a
# fresh copy, so no config applies. The Search dialog the tool opens at start
# is a separate window and does not change the frame.
@{
    Cases = @(
        @{ Name = 'iconsext'; Tool = 'iconsext'; Orig = 'iconsext\iconsext.unpacked.exe'; Class = 'IconsExtract'
            Configs = @('Release|Win32'); ToolbarRgb = @(240, 240, 240); CompareXY = $true }
    )
}
