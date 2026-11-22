# HeapMemView frame. The original creates it at (0,0), 640 x 480, so the
# position is compared too. Settings live in HeapMemView.cfg beside the exe,
# which ui-loop's fresh copies never have.
@{
    Cases = @(
        @{ Name = 'heapmemview'; Tool = 'HeapMemView'; Orig = 'heapmemview-x64\HeapMemView.exe'; Class = 'HeapMemView'
            Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240); CompareXY = $true }
    )
}
