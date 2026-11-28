# SimpleProgramDebugger frame. The original creates it with CW_USEDEFAULT, so
# only the size and the show state are compared. Settings live in
# SimpleProgramDebugger.cfg beside the exe, which ui-loop's fresh copies never have.
@{
    Cases = @(
        @{ Name = 'simpleprogramdebugger'; Tool = 'SimpleProgramDebugger'; Orig = 'simpleprogramdebugger-x64\SimpleProgramDebugger.exe'
            Class = 'SimpleProgramDebugger'; Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240) }
    )
}
