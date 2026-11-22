# WinUpdatesView frame: CW_USEDEFAULT geometry and the light toolbar, original
# against rebuild. Settings live in a .cfg beside the exe, and ui-loop runs each
# side from a fresh folder, so no config applies.
@{
    Cases = @(
        @{ Name = 'winupdatesview'; Tool = 'WinUpdatesView'; Orig = 'winupdatesview-x64\WinUpdatesView.exe'; Class = 'WinUpdatesView'
            Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240) }
    )
}
