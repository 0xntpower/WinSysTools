# TaskSchedulerView regress cases: the eight /s* exports, original against rebuild.
#
# The input is this machine's scheduled tasks, read without elevation, the same
# for both sides. Status, Last Task Result, Last Run, Next Run, Missed Runs,
# Running Instances and the task file modified time change while the cases run,
# so the cases export every other column through /Columns. Each side reads a
# fresh /cfg in its work folder. integration.ps1 adds a synthetic task for the
# markup, ANSI and task-operation cases.
@{
    # The HTML credit line links to this project where the original links to
    # nirsoft.net (deliberate deviation, analysis\TaskSchedulerView.md).
    Normalize = @{
        TaskSchedulerView = @(@{ Pattern = 'https://github\.com/0xntpower/WinSysTools|https://www\.nirsoft\.net/'; Replace = '<home>' })
    }

    Cases = @(
        @{ Name = 'taskschedulerview-scomma'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Hidden,Task Folder,Executable File,Executable Arguments,Author,Description,Source,Run On Boot,Run On Logon,Run Daily,Run Weekly,Run Monthly,COM Handler Filename,COM Handler Description,COM Handler Class,Action Types,Run On Event,Triggers,Task Owner,Priority,Running User Account,Highest Privileges Run,Start Directory,Allow Demand Start,Run Only If Network Available,Multi-Instances Policy,Wake To Run,Task File Created Time,Task Filename', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
        @{ Name = 'taskschedulerview-stab'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Hidden,Task Folder,Executable File,Executable Arguments,Author,Description,Triggers,Task Owner,Running User Account,Task File Created Time,Task Filename', '/stab', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-stext'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Executable File,Run On Event,Action Types,COM Handler Class', '/stext', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-stabular'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Hidden,Task Folder,Priority', '/stabular', '{work}\out.txt'); Output = '{work}\out.txt'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-shtml'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Executable File,Description,Run On Event,COM Handler Description', '/shtml', '{work}\out.html'); Output = '{work}\out.html'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-sverhtml'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Executable File,Description', '/sverhtml', '{work}\out.html'); Output = '{work}\out.html'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-sxml'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Executable File,Description,Run On Event', '/sxml', '{work}\out.xml'); Output = '{work}\out.xml'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-sjson'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nAddExportHeaderLine=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Executable File,Executable Arguments,Description', '/sjson', '{work}\out.json'); Output = '{work}\out.json'; Encoding = 'utf16'; Timeout = 120 }
        @{ Name = 'taskschedulerview-sort-hide'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nHideMicrosoftTasks=1`r`nHideHiddenTasks=1`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Author,Triggers', '/sort', '~Triggers', '/sort', 'Author', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
        @{ Name = 'taskschedulerview-sort-folder'; Tool = 'TaskSchedulerView'; Orig = 'taskschedulerview-x64\TaskSchedulerView.exe'
            Files = @(@{ Name = 'tsv.cfg'; Kind = 'Text'; Encoding = 'ascii'; Content = "[General]`r`nSort=7`r`n" })
            Args = @('/cfg', '{work}\tsv.cfg', '/Columns', 'Task Name,Task Folder,Action Types', '/scomma', '{work}\out.csv'); Output = '{work}\out.csv'; Timeout = 120 }
    )
}
