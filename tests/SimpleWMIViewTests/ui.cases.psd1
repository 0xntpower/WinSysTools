# SimpleWMIView frame: geometry and the light toolbar, original against rebuild.
# Settings live in a .cfg beside the exe, and ui-loop runs each side from a
# fresh folder, so no config applies. The query now runs on a worker thread, so
# the frame shows before the rows arrive.
@{
    Cases = @(
        @{ Name = 'simplewmiview'; Tool = 'SimpleWMIView'; Orig = 'simplewmiview-x64\SimpleWMIView.exe'; Class = 'SimpleWMIView'
            Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240) }
    )
}
