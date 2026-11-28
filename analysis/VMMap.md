# VMMap

Source-accurate C++20 and WTL recreation of the Sysinternals VMMap process
memory analyzer, snapshot path only. Original target `targets/sysinternals/vmmap64.exe`
(FileVersion 3.33, 748 KB, x64). Recreation in `src/VMMap/`.

## What it does

VMMap takes a snapshot of one process's virtual address space. A picker lists
running processes, then the main window shows a summary table of memory
categories over a detail list of every region. The recreation walks the address
space with `VirtualQueryEx`, reads per-page physical-memory attributes with
`QueryWorkingSetEx`, and classifies each region into the same categories the
original uses.

## Reverse engineering findings

Engine was the IDA idalib MCP (primary), cross-checked against the original's
own CSV dump. Resources were extracted with Resource Hacker.

### Manifest and window

- The embedded manifest (`resource 1 24`) requests **asInvoker**, not
  requireAdministrator. The description reads "Process handle and DLL viewer"
  and it depends on common-controls v6. The recreation matches asInvoker in
  `VMMap.manifest`, so same-user targets need no elevation. VMMap raises
  `SeDebugPrivilege` when available to reach more processes, which the
  recreation also does, best effort.
- Main window class is **VmMapClass**, built from the `MAIN_WINDOW` dialog
  template (376 x 355 dialog units, position 150, 150, `DS_CENTER`, resizable
  with `WS_THICKFRAME`, `WS_MAXIMIZEBOX`, `WS_MINIMIZEBOX`). Caption is
  "VMMap - Sysinternals: www.sysinternals.com". The recreation converts the
  376 x 355 dialog-unit footprint to pixels from the MS Shell Dlg 8pt base
  units and centers on the work area for the first launch. The template's
  extended style is 0x300, `WS_EX_WINDOWEDGE` plus `WS_EX_CLIENTEDGE`, and the
  recreation creates its frame with the same client edge, so both open at
  584 x 640 px at 96 DPI (corrected 2026-11-22, see the F3a section). Saved
  placement in the registry overrides on later launches.
- The summary pane is tree control id 1016 and the detail pane is tree control
  id 1003. The original draws its own multi-column trees. The recreation uses
  two report-mode list views, which carry the same columns.
- VMMap has **no toolbar band**. The bottom row holds four plain BUTTON
  controls (Timeline, Heap Allocations, Call Tree, Trace), so the toolbar
  light fix from the guide does not apply. `PinToLightMode()` keeps the menus,
  headers and list background light on a dark-mode system.

### EULA gate

`sub_140004128` composes `Software\Sysinternals\%s` with the per-tool name and
checks `EulaAccepted` (REG_DWORD) at, in order, `HKLM\Software\Sysinternals`,
`HKCU\Software\Sysinternals` and `HKCU\Software\Sysinternals\VMMap`
(`sub_140004098`). The `-accepteula` and `/accepteula` switches record consent
under the per-tool key. `Eula.h` mirrors this flow exactly.

### Columns

Two column-definition arrays live in `.rdata`, each record a string pointer, a
width and an alignment flag.

- Summary table (array at 0x14006c660): Type, Size, Committed, Private,
  Total WS, Private WS, Shareable WS, Shared WS, Locked WS, Blocks, Largest.
- Detail list (array at 0x14006c7d0): Address, Type, Size, Committed, Private,
  Total WS, Private WS, Shareable WS, Shared WS, Locked WS, Blocks, Protection,
  Details.

### Categories

`sub_14002A750` fills the summary tree, inserting the category rows in this
order: Image, Mapped File, Shareable, Heap, Managed Heap, Stack, Private Data,
Page Table, Unusable, Free, under a Total aggregate root. The category-name
pointers sit in a `.data` table around 0x1400801b0. `CategoryName` in
`MemSnapshot.h` reproduces the names exactly, including "Private Data" rather
than the short "Private" used in the column headers.

### Picker

The process picker is the `SELECT_OR_LAUNCH_DIALOG` tabbed dialog. Its select
tab lists columns Name, PID, User, Private Bytes, Working Set and Architecture
(table at 0x14006b698). The recreation reproduces the select tab as a single
process-select dialog with those columns. The second tab is the launch-and-trace
feature, out of scope.

## Snapshot model

- Walk with `VirtualQueryEx` from zero to the maximum application address, one
  detail row per returned region.
- Classification by `MEMORY_BASIC_INFORMATION`: `MEM_FREE` is Free, `MEM_IMAGE`
  is Image with the mapped file path, `MEM_MAPPED` is Mapped File with the path
  (or Shareable when no backing file), and `MEM_PRIVATE` is Stack, Heap or
  Private Data.
- Stacks come from each thread's TEB. `NtQueryInformationThread` gives the
  TEB base, and `NT_TIB.StackBase` at TEB offset 8 locates the stack
  reservation, whose allocation base marks the whole region as Stack.
- Heaps come from the PEB heap list. `NtQueryInformationProcess` gives the PEB
  base, and `NumberOfHeaps` at PEB offset 0xE8 with `ProcessHeaps` at 0xF0 gives
  the heap base array. Regions whose allocation base matches a heap base are
  Heap.
- Working-set columns come from the resident pages (see the fix pass below). Valid
  pages count toward Total WS, the Shared attribute bit splits Shareable WS from
  Private WS, a share count above one gives Shared WS, and the Locked bit gives
  Locked WS.
- Unusable is the granularity-locked part of each free block, computed from the
  64 KB allocation granularity. Free is the rest of the free block.
- The Total row sums the memory-type categories and excludes Free and Unusable.
- Header figures (Committed, Private Bytes, Working Set) come from
  `GetProcessMemoryInfo`.

## Out of scope

Reproduced in the menu and bottom buttons for fidelity, documented here as not
implemented, all part of the invasive launch-and-trace timeline feature that
injects a tracing DLL (the `TRACEDLL` resource and the Detours `.detourc` and
`.detourd` sections):

- Launch and trace, the trace snapshot interval and the timeline graph.
- Call Tree, Heap Allocations and the per-allocation stack traces.
- Fragmentation View, Strings and Configure Symbols.

## Build

VS 2022 Community MSBuild, PlatformToolset v143, stdcpp20, Unicode, static CRT,
x64 Debug and Release. Both configurations build clean. WTL headers from the
vendored copy in `third_party\wtl\include` through `$(WtlIncludeDir)`. Built from
`sysinternals.sln`.

## Validation

A benign `notepad.exe` was spawned and both the original and the recreation
were pointed at the same PID with the documented `-p <pid> <outputfile>`
command line, which dumps a CSV and exits. The recreation implements that same
headless dump, sharing its exporter with the GUI Save As.

Both reports carry identical summary and detail column layouts. On the same
process the categories and columns line up, and several figures match to the
byte after the KB conversion, for example on one run:

- Free size 135,284,359,232 KB in both, Free blocks 86 in both.
- Image size 392,924 KB, committed 391,352 KB, blocks 981, all identical.
- Mapped File size 97,928 KB, committed 97,928 KB, blocks 50, all identical.
- Total size and committed agree within the normal snapshot-to-snapshot drift.

Region-level checks on stable regions:

- notepad.exe and ntdll.dll images appear at the same base addresses in both,
  as category Image, Execute/Read on the code sections, with identical file
  paths in the Details column.
- The Thread Environment Block and Process Environment Block are Private Data,
  Read or Read/Write, and labeled.
- Stacks are category Stack with Reserved and committed sub-regions.
- Heaps are category Heap, Read/Write, labeled Heap ID N.

The recreation displays values in kilobytes in the GUI and in the CSV, matching
the original. The GUI launch geometry was 580 x 636 px at the time, 4 px short
of the original each way (superseded, see the F3a section). The window background renders light on a
dark-mode system. The main window over a notepad snapshot and the About credit
were checked on screen at the time. The screenshots were not kept, and
`tests\VMMapTests\ui.cases.psd1` now measures the geometry.

### MainFrame header and source split (2026-11-18)

`CMainFrame`'s window-class method bodies were moved out of `MainFrame.h` into a
new `MainFrame.cpp`, leaving the header with only the class shape: members, the
WTL macros, the message map and the method declarations. The move is behaviour
preserving and matches the WinObj split that came before it, followed by the HRC
clang-format pass over `src/VMMap`. `MemSnapshot.h` is a namespace of inline free
functions and data rather than a class, so it stayed a header and only took the
format pass. `MainFrame.h` went from 816 to 163 lines, the new `MainFrame.cpp`
is 744 lines, and the new unit was added to `VMMap.vcxproj`. Both x64
configurations rebuild clean.

The rebuilt Release binary was pointed at a `notepad.exe` spawned for the check.
The summary category table filled with all 11 category rows and the detail
region list filled with 607 region rows. The window came up at 580 x 636 px,
client 564 x 577, matching the first-launch footprint. No `ToolbarWindow32`
child exists, confirming VMMap has no toolbar band, so the toolbar light fix
stays inapplicable. Backgrounds read light under a `PrintWindow` capture: the
detail list at 255,255,255, the summary list at 240,240,240 and the menu bar at
255,255,255. The capture matches the pre-refactor window.

### Known differences

All consistent with a clean snapshot recreation and noted deliberately:

- The original splits a single allocation into a parent row and child
  sub-region rows in the detail list. The recreation shows one flat row per
  `VirtualQueryEx` region. Every region is present, without the parent grouping.
- The original marks images loaded at their ASLR address as "Image (ASLR)". The
  recreation shows "Image". The category is the same.
- Heap detection uses the PEB primary heap bases. Additional heap segments
  beyond a heap's base are not followed, so a small amount of heap shows as
  Private Data. The combined Heap and Private Data figures stay consistent.
- The Private column (committed private bytes) is counted for private regions.
  The copy-on-write private commit inside images is reported as zero, so the
  Total Private figure runs a little under the original. The Private WS column,
  which is read from the working-set attributes, matches.
- Managed Heap needs the .NET data-access layer and is not detected. A managed
  process's garbage-collected memory would show as Private Data. Page Table is
  kernel-side memory not visible through `VirtualQueryEx`. Both rows are present
  and read zero, as they do for a native process such as notepad.

## Security and safety

VMMap reads the memory map, which is addresses, sizes, types and protection,
never memory contents. Validation used only a benign notepad spawned for the
test. No view-contents path exists. The tool is pure user mode with no kernel
driver.

## Review fix pass (G1, 2026-11-22)

Rows from `.full-review\fix-index.md` handled in this pass: V-M1, V-L1, V-L2, Q-M13, A-M1, A-M3, A-M8, B-L3, B-L4, B-L12, D-M5, D-M11, and the shared clipboard copy (1A-L4).

### What changed

- **Capture cost (V-M1, V-L1).** One capture reads the drive letters once and names each image or mapped allocation once, instead of a `QueryDosDeviceW` per drive letter for every region. The working set is read with one `QueryWorkingSet` call for the resident pages and one `QueryWorkingSetEx` call over just those pages for the Locked bit, then bucketed into the regions by address, instead of a `QueryWorkingSetEx` call over every committed page, region by region. The figures are the same: Valid pages give Total WS, the Shared bit splits Shareable from Private, a share count above one gives Shared, Locked gives Locked.
- **Process picker (V-L2).** Names, private bytes and working sets come from one `SystemProcessInformation` call, and each account name is looked up once per SID. Each process is still opened for its user and architecture, and one that cannot be opened is still listed with blank user and sizes, as before.
- **Save (Q-M13).** The CSV, with its byte order mark, is written through the shared `WriteAll`, so a short write fails the save. Save As already showed `Unable to write the output file.` on failure, and the `-p <pid> <file>` dump already exits 1.
- **Settings and actions (A-M1, B-L4).** `Settings.h` reads and writes `ShowFreeRegions`, `WindowPlacement` and `Font` through the shared `RegKey`, every write checked. A stored face name without a terminator is cut at 31 characters. Empty Working Set is `vm::EmptyWorkingSet`, which returns the Win32 error, and the snapshot is retaken only when the trim went through.
- **Shared units.** The gate is `common\Eula.h` with the descriptor in `VMMap.cpp` (A-M3), the same keys this note's EULA section gives from `sub_140004128`: HKLM `Software\Sysinternals`, HKCU `Software\Sysinternals`, then HKCU `Software\Sysinternals\VMMap`. The local handle class is gone in favour of `rews::UniqueHandle` and `rews::UniqueFile` (B-L3). `THREAD_BASIC_INFORMATION` stays local with size checks and the process basic information comes from `common\NtDefs.h` (A-M8). Copy uses `rews::CopyTextToClipboard`. A Find dialog that fails to create is freed (B-L12).

### Validation

- The `-p <pid> <file>` dump of the snapshot build and of this build, run one after the other on the same seed process through quietrun, are identical, all 205 lines, including every working-set column.
- `tests\VMMapTests` (Debug, Release, Asan and Analyze x64): the drive map and its separator rule, the new working-set reading against the old per-page reading region by region on a suspended child, the totals, the child's image named, the exact CSV text of a synthetic snapshot, the hostile export strings kept whole in their cells, a save into a missing folder and over a locked file reported, the process list against a direct query of a child, the settings round trip with an unterminated face name, and Empty Working Set on a child and on a missing PID.
- Build: Debug and Release x64 rebuilt, 0 warnings. `check-hardening.ps1` clean. `tests\gui\ui-loop.ps1 -Case vmmap`: 580 by 636 with the config cleared, as before.
- The claim in the Validation section above that 580 by 636 matches the original does not hold on this machine: `vmmap64.exe` opens at 584 by 640 with the config cleared, measured on the hidden desktop. Not changed in this pass (closed by F3a, see below).

No visible output changed, so there is no deviation entry for this pass.

## First-launch size (F3a, 2026-11-22)

G1-3 closed. The 4 px gap came from the extended style. The original's `MAIN_WINDOW` template, read from `vmmap64.exe`'s resources, is a DIALOGEX with style 0x84CF0858 and extended style 0x300 (`WS_EX_WINDOWEDGE | WS_EX_CLIENTEDGE`), 376 x 355 dialog units at 150, 150, MS Shell Dlg 8. The client edge adds 2 px on every side. The recreation now passes the same client edge to `AdjustWindowRectEx` and to `CreateEx` (`kFrameExStyle` in `VMMap.cpp`), so the client stays 564 x 577 and the window grows to the original's size, with the same sunken edge around the panes.

Evidence, `tests\gui\ui-loop.ps1 -Case vmmap` with `REWS_TARGETS` set and the config cleared, on the hidden desktop:

- before: rebuild 580 x 636 at 990, 378, original 584 x 640 at 988, 376
- after: both 584 x 640 at 988, 376

The ui case now measures the original too and compares the position. Proven against the original, so no deviation entry. Debug and Release x64 build clean, `check-hardening.ps1` clean, `VMMapTests` 4 of 4. The `-p` dump is untouched by this change.
