# Process Explorer (procexp) recreation

Source-accurate C++20 plus WTL recreation of the Sysinternals Process Explorer, built as a focused core subset. The flagship is very large, so the work reproduces the live process tree, the per-process data engine, the DLL and handle lower panes, a per-process properties sheet, the colour scheme, the menu, the toolbar and Find, and stubs the rest for fidelity.

Original analysed: `targets/sysinternals/procexp64.exe`, version 16.0, July 2023 build, x64.

## Reverse engineering findings

Engines used: IDA idalib MCP as the primary decompiler (session opened and closed cleanly), plus string and resource extraction. The resource set and manifest came out of Resource Hacker and mt.exe, and the runtime facts came from IDA and the wide-string dump. The findings cross-checked across all three sources.

### Identity and manifest
- Embedded manifest (resource 1), matched byte-for-fact by the rebuild:
  - `name="Process Explorer"`, `version="16.0.0.0"`, `type="win32"`
  - `description` of `Process handle and DLL viewer`
  - dependency on `Microsoft.Windows.Common-Controls` `6.0.0.0` (the v6 themed controls, so the dark-toolbar fix applies)
  - `requestedExecutionLevel level="asInvoker" uiAccess="false"`. Process Explorer runs as the invoker and gains full detail only when the user chooses Show Details for All Processes, which relaunches it elevated. No requireAdministrator.
  - `dpiAware` true
  - a `compatibility` block listing the five supportedOS GUIDs (Windows 7 through Windows 10)
- Window class name: `PROCEXPLORER` (registered through a generic window factory at `sub_14006B190`, with the class string at `0x1401312C8`).
- Window title: `Process Explorer - Sysinternals: www.sysinternals.com`, with the current user context appended as `[COMPUTER\user]`.

### EULA and settings
- EULA value name `EulaAccepted` (REG_DWORD), checked under `HKLM\Software\Sysinternals`, then `HKCU\Software\Sysinternals`, then `HKCU\Software\Sysinternals\Process Explorer`. The `-accepteula` and `/accepteula` switches record consent under the per-tool key without prompting. This mirrors the shared Sysinternals gate.
- Settings key: `Software\Sysinternals\Process Explorer`.
- Colour setting value names confirmed in the binary: `ColorOwn`, `ColorServices`, `ColorPacked`, `ColorImmersive`, `ColorRelocatedDlls`, `ColorJobs`, `ColorDelProc`, `ColorNewProc`, `ColorNet`, `ColorProtected`, `ColorSuspend` (each with a `Dark` variant), plus `HighlightDuration` and `HighlightOwnProcesses`. The default RGB values are applied at runtime by the settings reader rather than stored statically, so the colour variables at `0x14018E3D8` read as zero in the image. The recreation reproduces the default light scheme and honours the registry values when present.

### Geometry
Corrected 2026-11-22 (F3a). The global at `0x14016C468` is WTL's `rcDefault`, used for the creation rect of every window, so the main window is created at CW_USEDEFAULT. But the settings reader `sub_14007D220` starts from its own placement before it reads the registry: length 44, showCmd 1 and the normal rect 100, 50, 900, 650 scaled from 96 DPI by the screen's LOGPIXELSX and LOGPIXELSY. `sub_140073C30` applies that placement with `SetWindowPlacement` right after creation, so with no saved value the original opens at 800 x 600 at 100, 50. The recreation now does the same (`pe::DefaultPlacement`). The earlier text here said the system default size applied.

### Resources
The real main menu (resource 101), its accelerators (resource 101), the About box layout, and the application icon (resource 101) were taken from the extracted resources. The menu is reproduced in full so every command id matches the original, with out-of-scope items stubbed or greyed. The embedded 37 KB `150 BINRES` blob is the tool's helper PE and is not needed, since no kernel driver is written or loaded.

## Core reproduced

- Process tree as an indented report list. Processes nest under their parent by parent PID plus a creation-time check that rejects a reused parent id, with orphans and the system processes rooted at the top. Each row carries the process icon and the columns Process, PID, CPU, Private Bytes, Working Set, Description and Company Name. A one second timer refreshes it.
- Data engine over `NtQuerySystemInformation(SystemProcessInformation)`, one call giving every process with its CPU times, memory counters, handle and thread counts, and the threads inline. CPU percent is the kernel plus user time delta over the refresh interval against wall time times the processor count. Private Bytes comes from PrivatePageCount and Working Set from WorkingSetSize. The image path comes from QueryFullProcessImageName, the Description and Company Name from the image version info, the icon from the image, and the owning user from the process token. Metadata is cached by process identity so each refresh only pays for new processes.
- Lower pane with a View menu toggle between DLLs and Handles. DLLs enumerate through Toolhelp Module32 with Name, Description, Company Name and Path. Handles enumerate through `NtQuerySystemInformation(SystemExtendedHandleInformation)` filtered to the PID, each duplicated into the viewer so NtQueryObject resolves the Type and Name.
- Per-process Properties sheet with an Image tab (path, command line, current directory, user, start time, parent, PID, description, company, version), a Threads tab (TID, CPU, start address) and a TCP/IP tab (connections via GetExtendedTcpTable for IPv4 and IPv6).
- Row colour scheme in the light default: own processes light blue, service-hosting processes pink, suspended processes gray, newly created processes flash green and exited processes flash red for the highlight duration. Service processes are found by mapping active service PIDs through EnumServicesStatusEx. Suspended is derived from every thread being in the suspended wait state.
- The full menu, a light toolbar built from an icon image list with the shared PinToolbarLight plus WM_ERASEBKGND fix, a status bar showing the process count and processor count, update-speed selection with a Paused state, column-ordered Save to a tab-separated file, and Find Handle or DLL which searches every process's handles and modules for a substring.
- Kill, Suspend and Set Priority are wired for fidelity. Kill asks for confirmation. These were validated by inspection and never exercised against a real process.

## Validation

Launched the rebuild and the original side by side on the same machine.

- Toolbar: the `ToolbarWindow32` empty area reads RGB 240,240,240 across five sample points. The band is light on a dark-mode system, matching the other tools.
- Geometry: superseded by the F3a section. The first run did not match the original (CW_USEDEFAULT against the original's 800 x 600 default). Saved WindowPlacement restores on later runs.
- Tree and data against the original for a stable set of processes: parent and child nesting matches (System Idle to System to smss and Memory Compression, wininit to services to the svchost group), and the PID, Description and Company Name match exactly for Registry 276, smss 836, Memory Compression 3344, csrss 1304, wininit 1396, services 1480, svchost 1712, WmiPrvSE 4560 and 5128, CrossDeviceService 14144, SearchHost 15104 and WidgetService 6452. Private Bytes and Working Set match within refresh drift. CPU tracks sensibly, with the System Idle Process high and ordinary processes low.
- Row colours match the scheme: service-hosting svchost rows render pink and the user's own processes render light blue, as in the original's light theme.
- Lower pane on a benign process launched for the test. For cmd.exe the DLL view lists the nine loaded modules with Description, Company Name and Path (cmd.exe, ntdll.dll, KERNEL32.DLL, KERNELBASE.dll, ucrtbase.dll, Wldp.dll, msvcp_win.dll, combase.dll). The Handle view lists 83 handles with Type and Name resolved, including the `\KnownDlls` Directory, the Image File Execution Options Key, and Event, TpWorkerFactory, IoCompletion and WaitCompletionPacket entries.
- Properties for cmd.exe: the Image tab shows the path `C:\Windows\System32\cmd.exe`, the exact command line, the current directory, the user `<user>`, the parent PID, the start time, and the version 10.0.26100.1. The Threads tab lists the thread ids.
- About credit renders exactly: `Independent source-accurate recreation of Process Explorer by Sysinternals, through reverse engineering and rewritten in modern C++20 & WTL 10.` and `Author: 0xntpower`, with a Sysinternals link.
- Build: Debug and Release, x64, both clean with VS 2022 Community MSBuild and the v143 toolset.

### MainFrame header and source split

The `CMainFrame` window-class method bodies were moved out of `MainFrame.h` into a new `MainFrame.cpp`, matching the WinObj layout. The header keeps the class shape alone: the members, the `DECLARE_FRAME_WND_CLASS` macro, the message map, the static constants and the method declarations. The move is behaviour-preserving, with the HRC clang-format pass applied to both files. `MainFrame.h` went from 1121 to 224 lines, and `MainFrame.cpp` is 1135 lines. The new source was added to the project under ClCompile.

Rebuilt and revalidated the Release x64 binary after the split:
- Both Debug and Release x64 rebuild clean.
- The toolbar `ToolbarWindow32` empty area reads RGB 240,240,240 across five sample points.
- The process tree fills with the seven columns (Process, PID, CPU, Private Bytes, Working Set, Description, Company Name) over the full live row set.
- Row colours render by the scheme, measured with real pixels: an `svchost.exe` service row reads RGB 255,225,225 pink and the viewer's own `ProcessExplorer.exe` row reads RGB 204,232,255 blue.
- The lower pane shows the DLL list for a benign `cmd.exe` launched for the check, nine modules, found by matching its PID in the tree.
- Window geometry restores from the saved WindowPlacement as before, unchanged by the split.

### Notes and known limits
- Thread start addresses come back as zero from `SystemProcessInformation` for a non-elevated viewer, because the modern kernel withholds that field. Full start-address and stack resolution needs elevation plus symbols, which is out of scope. The Threads tab still shows the TID and CPU.
- Handles and DLLs of a higher-integrity or AppContainer process are not readable without elevation, so those panes come up empty for such a target, matching the original without Show Details for All Processes. The Windows 11 Store Notepad runs in an AppContainer, so the validation used a classic Win32 process launched for the test.
- The upper pane is an indented report list that shows the tree fully expanded, which is the original's default state. Per-node expand and collapse with connecting tree lines is not reproduced.
- The colour defaults follow the original's light scheme by appearance. The exact default RGBs are set at runtime by the original rather than stored in the image, so they were not byte-extracted. The registry values are honoured when present.
- The dynamic Users menu that the original adds for multiple sessions is not reproduced.

## Out of scope (stubbed for fidelity or omitted, no kernel driver)

Reproduced as menu items, columns or tabs for fidelity where it was cheap, with the body left empty or omitted:
- VirusTotal integration and its column
- the System Information graphs window (CPU, memory, I/O, GPU)
- the toolbar CPU-history mini-graph and the tray icons
- the extra property tabs: Performance, Performance Graph, GPU, Disk and Network, .NET tabs, Environment, Strings, Security, Job
- kernel-driver-backed data such as thread stacks with symbols and deeper handle detail, since no kernel driver is written or loaded
- Replace Task Manager, which writes the Image File Execution Options registry
- Run as Limited User and Run at different privilege
- configure symbols
- save and column-set persistence beyond the basics (window placement, update speed, lower-pane mode and font are saved)
- Column Heatmaps, the Difference Highlight Duration dialog body, and the Theme switch (the recreation is pinned to light mode by design)

## Files

- `src/ProcessExplorer/ProcessExplorer.cpp` entry point, the EULA descriptor for `common\Eula.h`, command line
- `src/ProcessExplorer/NtApi.h` the ntdll entry points and the object-information records, over `common\NtDefs.h`
- `src/ProcessExplorer/ProcessData.h` the live process data engine and the process actions (kill, suspend, priority)
- `src/ProcessExplorer/Modules.h` the DLL list for one process, with the version info cache
- `src/ProcessExplorer/Handles.h` one handle snapshot walked for the lower pane or for Find, and the File name watchdog
- `src/ProcessExplorer/Find.h` the Find Handle or DLL search, run on a worker thread
- `src/ProcessExplorer/Settings.h` the registry settings
- `src/ProcessExplorer/MainFrame.h` the main window class shape
- `src/ProcessExplorer/MainFrame.cpp` the main window bodies: owner-data tree, lower pane, toolbar, colours, commands
- `src/ProcessExplorer/Dialogs.h` About, the property sheet and the Find Handle or DLL dialog
- `src/ProcessExplorer/res/ProcessExplorer.rc` menu, accelerators, icon and dialogs
- `src/ProcessExplorer/ProcessExplorer.manifest` matched to the original

## Find Handle or DLL and handle names (2026-11-22)

Find called `EnumHandles` once per process, and each call took a full `SystemExtendedHandleInformation` snapshot. It also read version info for every module of every process, which Find never shows. `ForEachHandle` now walks one snapshot and opens each owner once, Find uses it for all processes in one pass, and `EnumModules(pid, false)` skips version info. Hits keep the old per-process order, DLLs first.

File handle names are queried on a reusable worker with a 200 ms timeout, matching the original's watchdog thread. A stuck worker is abandoned and replaced, at most eight times per process lifetime, after which File names are skipped. The lower pane goes through the same path.

Measured with console harnesses built against the old and new headers, searching `windows` across 876 processes on the review machine. The new code finished in 2.8 s. The old code hung for good in its 21st process, one thread blocked in `NtQueryObject` on a File handle (wait reason Executive), which is the freeze the worker now prevents. For the 20 processes the old code finished, both return the same 3,744 hits, apart from one DLL loaded between the two runs.

Known at the time: Find listed its own process's modules under PID 0, because a Toolhelp module snapshot of PID 0 means the current process. Fixed in the review fix pass below.

## Review fix pass (G1, 2026-11-22)

Rows from `.full-review\fix-index.md` fixed in this pass: P-H1, P-M1, P-M2, P-L1 to P-L4, S-M23, S-L24, Q-M18, Q-M13, A-M1, A-M3, A-M5, A-M8, A-H1, B-L3, B-L4, B-L8, T-M12, T-H6, D-L6, O-L5, and the PID 0 module listing left open by the Find fix.

### What changed

- **Refresh cost (P-H1, P-M1, P-L1 to P-L4, P-M2).** The tree is an owner-data list (`LVS_OWNERDATA`) served from `m_rows` through `LVN_GETDISPINFO`, with the indent and icon in the same callback. A tick sets the item count and repaints only the rows whose PID, start time, depth, flags, memory or CPU text changed. The lower pane is rebuilt when the user selects another process, when the view switches between DLLs and Handles, and on F5, never by a tick. Selection changes made by the frame's own `RestoreSelection` are ignored. Module version info is cached by path for the life of the window. The engine keeps its `SystemProcessInformation` buffer between ticks and starts from last tick's size, builds the thread CPU map from this tick's threads only, so a reused TID starts from zero, reserves the thread rows, moves the rows instead of copying them, reads each token once for both the user name and the own-process flag, and caches SID to name. The service set is read again only when a new PID appears or every ten ticks. The first refresh is posted, so the frame paints before every process is resolved.
- **Stale rows (S-M23).** Kill, Suspend and Set Priority copy the PID and start time out of the row before any prompt, then open the PID with `PROCESS_QUERY_LIMITED_INFORMATION` added and compare `GetProcessTimes` with the copied start time. A PID that now belongs to another process, or no process at all, is left alone.
- **Errors (S-L24, Q-M13).** The three actions and Save report a failure in a message box titled `Process Explorer`. The texts are the original's own strings, `Error terminating process`, `Unable to suspend the process`, `Unable to set process priority` and `Error saving %s`, followed by the system's reason. Resume uses `Unable to resume the process`. Save writes through the shared `WriteAll`, so a short write is an error. The actions live in `ProcessData.h` as `KillProcess`, `SuspendOrResume` and `SetProcessPriority`, each returning a Win32 code (A-M1).
- **Settings (A-M1, B-L4).** `Settings.h` reads and writes the same values as before through the shared `RegKey`: `RefreshRate`, `ShowLowerPane`, `LowerPaneView` and `HighlightDuration` as REG_DWORD (read from any value of up to four bytes, as before), `WindowPlacement` and `Font` as REG_BINARY. Every write is checked. A stored `Font` whose face name has no terminator is cut at 31 characters.
- **Find (Q-M18, T-H6, B-L8).** The search is `pe::FindHandlesAndDlls` in `Find.h`, run on a `std::jthread` with a stop token and handed back through the shared `PostOwned`. It reads a copy of the process list, so ticks can refresh the frame while it runs. A `PE_HANDLE_SNAPSHOT` seam in `Handles.h` lets ProcessExplorerTests count the handle snapshots, and the shipped build uses the default.
- **PID 0.** `EnumModules(0)` returns nothing. A Toolhelp module snapshot of PID 0 means the calling process, so Find used to list Process Explorer's own DLLs under the System Idle Process.
- **File name watchdog.** Each handle walk owns its watchdog worker (`NameQuery`), so the lower pane on the UI thread and Find on its worker never share one. An idle worker is stopped and joined when the walk ends. The cap of eight abandoned workers is now one process-wide atomic count.
- **Shared units (A-M3, A-M5, A-M8, A-H1, B-L3).** The local `Eula.h` is gone. The gate is `common\Eula.h` with the descriptor in `ProcessExplorer.cpp`: HKLM `Software\Sysinternals`, HKCU `Software\Sysinternals`, then HKCU `Software\Sysinternals\Process Explorer`, any nonzero value, the 64-bit view, acceptance recorded on every accepted run, a Yes/No box. That is the order this note's EULA section gives, and rea confirms it at `procexp64.exe` `0x14005E350`, which also opens the per-tool key with `KEY_QUERY_VALUE | KEY_WOW64_64KEY`. The behaviour is unchanged. `NtApi.h` takes its structures and the system query from `common\NtDefs.h` and keeps only the two object-information records with their own size checks. `EnumModules` and `EnumHandles` return `rews::ScanResult`. The handle owners are `rews::UniqueHandle`. The frame derives from `rews::LightToolbarFrame` in place of its own `WM_ERASEBKGND` handler, and still calls `PinToolbarLight` after the toolbar is made.
- **Analyze.** The three property pages pass `0U` as their title instead of WTL's null default, which `/analyze` flags (C6387). The title still comes from the dialog resource.

### Deliberate deviations

- The lower pane no longer refreshes once a second. The original updates its DLL and handle views while a process stays selected. Here it shows the state at selection time until the selection changes, the view changes or F5 is pressed (P-H1). Every tick used to take a full system handle snapshot and reset the pane's scroll position.
- Kill, Suspend, Set Priority and Save show an error box when they fail (S-L24, Q-M13). The original does the same: its kill at `0x1400C4C80` reports `Error opening process` when `OpenProcess` fails and `Error terminating process` when `TerminateProcess` fails, through its error helper at `0x1400C56E0`. The rebuild uses the second text for both, followed by the system's reason, and the exact layout of the original's helper was not read.
- The status bar adds why the lower pane is empty, for example `OpenProcess: Access is denied.`, after the process and CPU counts (A-M5, lead decision). The original shows an empty pane.
- While Find runs the dialog caption reads `Searching...`, Search is disabled and Cancel stops the search, keeping the hits found so far. When it ends the caption returns to `Process Explorer Search`. The original (`0x1400C2BF7`) shows `Searching...` and then `%d matching items.` in a status line inside the dialog (control `0x545`) and enables and disables its buttons the same way. The rebuild's dialog template has no such line, so the caption carries the first text and the count is not shown.
- Find no longer lists Process Explorer's own DLLs under PID 0.
- The frame paints once empty before the first refresh fills it (P-L4).

### Validation

- Baseline: the four tools built from a `git archive` of f3651ac. A console harness compiled against the before and after headers started a seed child holding a named event, a temp file and `msimg32.dll`, then dumped the engine row of the seed, its DLL list with descriptions, its named handles, and Find for the event name and for `msimg32`. The two dumps are identical except `PID0MODS`, the module count of PID 0, which went from 10 (the harness's own modules) to 0.
- The toolbar of the Release x64 frame reads 240,240,240 on the hidden desktop in dark mode, before and after. A PrintWindow capture of the new frame shows the indented tree with icons, the own-process blue rows and every column filled through the owner-data callback.
- `tests\ProcessExplorerTests` (Debug, Release, Asan and Analyze x64) covers the formatting, the settings round trip with an unterminated face name and a write-protected key, the engine row, modules and handles of a seed child, PID 0, a denied `OpenProcess` reported as `OpenProcess: Access is denied.`, Find with exactly one handle snapshot per search and a stop request, the actions against a stale start time, the real one and a child whose DACL denies them, the real frame with a process selected in the Handles view (one snapshot for the selection, none for five ticks, one for F5), Save and a Save into a missing folder, 20 stuck pipe reads (about 2.1 s, 8 workers parked, a second walk under 0.4 s) and a normal exit while workers stay parked on another process's handles. `tests\ProcessExplorerTests\perf\snapshots.ps1` records the two snapshot counts in the perf lane.
- On the review machine Find did not return the seed's File handle name, before or after this pass. More than eight stuck File handles in other processes use up the watchdog during one search, after which File names are skipped for the rest of the process lifetime. The test notes it instead of failing. (Superseded by the F3a section below: the budget is per walk now, under a 64-thread lifetime cap.)

## Window, kill prompt and File name budget (F3a, 2026-11-22)

### What changed

- **First-run window (G1-1).** With no saved `WindowPlacement` the frame takes the original's default placement, `pe::DefaultPlacement` in `Settings.h`: showCmd 1 and 100, 50, 900, 650 scaled by the screen DPI, as `sub_14007D220` sets it at `0x14007D283` (see Geometry above). A saved placement is applied as before.
- **Kill prompt (G1-4).** `Are you sure you want to kill <name>?` with OK and Cancel and the warning icon, caption `Process Explorer`, which is `sub_1400C4C80`: the format string at `0x140137A70`, `MessageBoxW` with `uType` 0x31, the process image name as the argument. The original asks only when its ConfirmKill option is on, and that option defaults to on (settings table entry at `0x14016EFB0`, default 1.0). The recreation has no such option and always asks, as before. The text is built as a `std::wstring`, so a long name can no longer overrun the old 256-character buffer.
- **File name budget (G1-2).** The cap of eight abandoned workers for the whole process lifetime is split in two: `kMaxAbandonedPerWalk` (8) bounds how long one walk can wait, and every walk, each Find search and each lower-pane fill, starts with a fresh budget. `kMaxAbandonedWorkers` (64) stays a hard lifetime cap on parked threads. A query reserves its slot before it starts, so two walks at once cannot pass the cap. A handle that timed out once is remembered by owner PID and handle value (`g_stuckHandles`, at most 64 keys) and skipped by later walks, so a new search spends its budget on handles not seen stuck before instead of parking another thread on the same stuck pipe. Once the lifetime cap is reached File names are skipped, as before.

### Deliberate deviations

- 2026-11-22: kill asks with OK and Cancel like the original, but only OK kills. The original also kills when `MessageBoxW` fails and returns 0.

### Evidence

- Window, with `HKCU\Software\Sysinternals\Process Explorer` exported, cleared for each run and imported back, measured by a child-window probe on the hidden desktop: `procexp64.exe` (class `PROCEXPLORER`) 800 x 600 at 100, 50, client 784 x 541. The rebuild before: 1920 x 1023 at 286, 286. After: 800 x 600 at 100, 50, client 784 x 541. The ui case stays rebuild only, because the original's toolbar follows the dark theme.
- Kill prompt: proven from IDA as above, not exercised against a process.
- `tests\ProcessExplorerTests`: the default placement at 96 and at 144 by 120 DPI, the frame opened with an empty throwaway HKCU taking it, and the stuck test rewritten: 72 blocked pipe reads walked 11 times. Each of the first eight walks parks exactly 8 new workers, the next three park none, 64 threads in all, 64 known stuck handles, a first walk inside its bound and a last walk under 1.5 s. The other-process walk parks 8. Find on the seed is repeated until its File handle turns up or the cap is reached.
- On this machine a scratch counter found 620 File handles in 403 other processes whose name query does not return within 200 ms (559 with access `0x0016019F`, of 1,968 handles with that mask). `GetFileType` returned at once on every one of them (619 pipes, one disk file). So the tests' Find reaches the 64-thread cap after nine searches without reaching the seed's file. Raising the cap, or skipping pipes once it is reached, would need a decision, and is not done here.
- Debug and Release x64 build clean, `check-hardening.ps1` clean, `ProcessExplorerTests` 4 of 4 (Debug, Release, Asan, Analyze). No regress case exists for this GUI tool.
