# TaskSchedulerView frame: CW_USEDEFAULT geometry and the light toolbar, original
# against rebuild. Settings live in a .cfg beside the exe, and ui-loop runs each
# side from a fresh folder, so no config applies.
@{
    Cases = @(
        @{ Name = 'taskschedulerview'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'; Class = 'TaskSchedulerView'
            Configs = @('Release|x64'); ToolbarRgb = @(240, 240, 240) }
    )
}
