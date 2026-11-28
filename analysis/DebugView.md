# DebugView

Source-accurate recreation of the Sysinternals **DebugView** utility as a C++20
plus WTL GUI app under `src/DebugView/`. The recreation reproduces the Win32
user-mode capture path, the report list, the time formatting, the clock-time
versus elapsed toggle, Clear, autoscroll, Save, Copy, Find and the
include/exclude/highlight filter. The kernel capture path is reproduced in the
menu and the toolbar but the driver load itself is left out of scope and
documented below.

Original binary: `targets/sysinternals/Dbgview64.exe`, DebugView 4.x, x64,
imagebase `0x140000000`, 3544 functions. Raw Win32 (CreateWindowExA,
RegisterClassExA, CreateToolbarEx), ANSI APIs, a custom-drawn output pane. The
recreation keeps the menu, toolbar and command ids but renders output through an
owner-data report `CListViewCtrl`, which is the intended modernization.

## Reverse engineering findings

### Win32 capture, the DBWIN protocol (no driver)

The user-mode capture is set up in `sub_140005710` and serviced in
`sub_14000A960`. It creates the standard DBWIN monitor objects, with a `%s`
prefix that is empty for local capture and `Global\` for global capture.

- Shared section `DBWIN_BUFFER`, `CreateFileMappingA(INVALID_HANDLE_VALUE, sa,
  PAGE_READWRITE, 0, 0x1000, ...)`, so 4 KB.
- Auto-reset events `DBWIN_BUFFER_READY` and `DBWIN_DATA_READY`.
- A named mutex `DBWinMutex` marks the single live monitor.
- A permissive security descriptor,
  `D:(A;;GRGWGX;;;WD)(A;;GA;;;SY)(A;;GA;;;BA)(A;;GRGWGX;;;AN)(A;;GRGWGX;;;RC)(A;;GRGWGX;;;S-1-15-2-1)S:(ML;;NW;;;LW)`,
  grants read, write and execute to Everyone with a low mandatory label, so a
  writer of any integrity level can reach the objects.

Buffer layout, confirmed in `sub_14000A960`: the first four bytes are the writer
process id (`*(DWORD*)buffer`), the message starts at offset 4 as an ANSI
string.

Protocol, confirmed from the setup and the message loop in `WinMain`
(`sub_14000ACE0`):

1. The monitor signals `DBWIN_BUFFER_READY`, meaning the buffer is free.
2. A process inside `OutputDebugStringA` copies its pid and line into the buffer
   and signals `DBWIN_DATA_READY`.
3. The monitor wakes on `DBWIN_DATA_READY`, reads the record, then signals
   `DBWIN_BUFFER_READY` again.

The reader splits each record on a newline and shows one line per segment. The
`byte_1400921B0` flag (default set, driven by the Force Carriage Returns option)
controls whether a record without a newline is shown at once or held back to
join the next record.

### EULA and -accepteula

`sub_140001EC0` is the shared Sysinternals license gate. The acceptance flag is a
`REG_DWORD` named `EulaAccepted` under `HKCU\Software\Sysinternals\%s`, where
`%s` is the application name `DebugView`. A set flag or the `-accepteula` or
`/accepteula` switch skips the modal agreement and records consent. A decline
stops the launch.

### Window geometry and class

The main window is created in `sub_140005520`:
`CreateWindowExA(0, "dbgviewClass", ..., WS_OVERLAPPEDWINDOW, X, Y, nWidth,
nHeight, ...)`. The defaults are set in `sub_140008730`: `X = 100`, `Y = 100`,
`nWidth = 500`, `nHeight = 300`, clamped against the virtual screen. A saved
placement in the registry overrides those on later launches. The window class is
`dbgviewClass`.

### Settings store

Settings live under `HKCU\Software\Sysinternals\DbgView` as an opaque 400-byte
`Settings` blob, plus `Recent`, `InFilters` (default `*`), `ExFilters`,
`HiFilters` and `HiCurFilters`. The default font is Courier New at weight 400.

### Menu, toolbar and commands

The `LISTMENU` resource and the `ACCELERATORS` resource give the command ids used
throughout. The toolbar is built in the WndProc (`sub_140005B80`) from the
`CreateToolbarEx` call at `0x140005D92`, with 20 buttons and the `TBBUTTON`
array at `0x140092300`. Each button's bitmap index into `BITMAP 400` was read
from that array:

| bitmap | command | label |
|-------|---------|-------|
| 22 | 40057 | Open |
| 0  | 40007 | Save |
| 19 | 40046 | Log to File |
| 2  | 40018 | Capture (events) |
| 17 | 40031 | Capture Kernel |
| 9  | 40026 | Pass-Through |
| 12 | 40028 | Capture Win32 |
| 6  | 40020 | Clear |
| 4  | 40019 | Autoscroll |
| 14 | 40029 | Clock Time |
| 16 | 40022 | Filter/Highlight |
| 11 | 40027 | History Depth |
| 7  | 40024 | Find |

### Kernel capture (out of scope)

The kernel path reads `DbgPrint` output through a helper driver. The original
embeds the driver and service blobs as resources `RCDBGSYS` and `RCDBGSVC`,
registers a service under `System\CurrentControlSet\Services\Dbgv` and talks to
`Dbgv.sys` through `DeviceIoControl`. The recreation keeps the Capture Kernel
menu item, the accelerator and the toolbar button, but the driver load is left
out of scope. Turning the option on shows a one-time note and keeps the option
off. The embedded driver and service blobs were removed from the extracted
resources, since they are Sysinternals binaries that must not be redistributed.

## Recreation layout

`src/DebugView/` holds the project. Key files:

- `Capture.h` reproduces the DBWIN monitor protocol on a reader thread and hands
  the lines to the window in batches, one `WM_DBG_LINE` wake-up per batch.
- `LineStore.h` keeps the captured lines and the filtered view, trimmed to the
  history depth.
- `DbgRow.h` holds one captured line (sequence, FILETIME, performance counter,
  pid, message).
- `Columns.h` defines the four columns `#`, `Time`, `PID`, `Debug Print`.
- `MainFrame.h` is the WTL frame, with the toolbar, the owner-data list, the
  filter view, custom-draw highlight, and every menu handler.
- `Config.h` loads and saves options under `HKCU\Software\Sysinternals\DbgView`,
  through the shared `common\RegKey.h`.
- The license gate is `common\Eula.h`, under `HKCU\Software\Sysinternals\DebugView`.
- `Filter.h` matches the include, exclude and highlight sets.
- `Dialogs.h` has the About, Filter and History Depth dialogs.
- `Export.h` writes the Save report and the Copy string.
- `res/DebugView.rc` carries the menu, accelerators, toolbar strip, icons and the
  rebuilt About box.

### Deliberate simplifications

- Settings are kept as readable named values under the original `DbgView` key
  rather than the original opaque 400-byte blob. The `EulaAccepted` flag is
  byte-faithful under `DebugView`.
- Highlight is rendered as a single yellow background through list custom draw,
  rather than the original's configurable per-rule colors.
- The cross-record line accumulation (Force Carriage Returns off) is not
  reproduced. The default one-line-per-record path is.
- The kernel driver load, remote connect, printing, log-to-file, crash dump and
  pass-through features are reproduced in the menu but not implemented, and are
  greyed so their state is honest.

## Validation

Built with VS 2022 Community MSBuild, PlatformToolset v143, x64 Debug and Release,
both clean. A small child process was spawned that called `OutputDebugStringA`
three times with known strings. A cross-process reader read the running
rebuild's list.

Capture, from the rebuild's own list (child pid 47532):

```
ROWCOUNT: 3
ROW 0: [0] [0.00000000] [47532] [DebugView recreation test line ALPHA]
ROW 1: [1] [0.21462970] [47532] [DebugView recreation test line BRAVO]
ROW 2: [2] [0.41702980] [47532] [DebugView recreation test line CHARLIE]
```

- Every line captured, with the correct pid from buffer offset 0, the exact
  message, and the right column order.
- The sequence numbers are dense (0, 1, 2).
- The elapsed-time column reflects the roughly 200 ms gaps between the three
  calls, which matches the writer timing.

Clock-time toggle, read back from row 0 of the time column:

```
ELAPSED row0 time: [0.00000000]
CLOCK   row0 time: [12:37:10.618]
```

Toggling Clock Time plus Show Milliseconds switched the column from elapsed
seconds to a wall-clock stamp.

Geometry, with the config cleared, matched the original first-launch rect:

```
WINDOWRECT: 100,100 500x300
```

Toolbar light check, three empty-area samples of the `ToolbarWindow32` child:

```
TBPIXEL x=478 y=12: 240,240,240
TBPIXEL x=470 y=12: 240,240,240
TBPIXEL x=460 y=12: 240,240,240
```

The toolbar reads 240,240,240, so the three-edit dark-toolbar fix holds.

About box, read from the control captions:

- `DebugView  (version 4.90)`
- `Independent source-accurate recreation of DebugView by Sysinternals, through
  reverse engineering and rewritten in modern C++20 && WTL 10.`
- `Author: 0xntpower`

The credit renders with the `&&` shown as a single ampersand, and a screenshot
confirmed the full box paints.

Status: done and validated. Win32 user-mode capture, columns, time formatting,
clock-time toggle, Clear, autoscroll, Save, Copy, Find and the filter all work.
Kernel capture is menu-only and documented above.

## Refactor -- CMainFrame bodies moved to MainFrame.cpp (2026-11-18)

The CMainFrame method bodies were moved out of MainFrame.h into a new
MainFrame.cpp, matching the WinObj split. The header now carries only the class
shape: members, the WTL macros, the message map, DECLARE_FRAME_WND_CLASS and the
method declarations. This was behaviour-preserving code motion plus the HRC
clang-format pass over the DebugView sources.

- MainFrame.h: 685 lines before, 145 after.
- MainFrame.cpp: new file, 755 lines, bodies in the same order, verbatim. The
  out-of-line definitions drop `override` on PreTranslateMessage and keep every
  WTL handler signature including the trailing `BOOL&`.
- clang-format ran with the repo .clang-format over `src\DebugView\*.cpp` and
  `src\DebugView\*.h`, so DebugView's own headers picked up the HRC style too,
  as the WinObj commit did. MainFrame.cpp was added to the project ClCompile.
- Rebuilt both x64 configs with VS 2022 Community MSBuild v143 and /t:Rebuild.
  Both clean.

Re-validation of the Release x64 rebuild, config cleared first. A separate writer
process (pid 26928) called `OutputDebugStringA` three times with known strings.
A cross-process reader read the running rebuild's owner-data list:

```
ROWCOUNT: 4
ROW 0: [0] [0.00000000] [30008] [Error: 31]
ROW 1: [1] [1.04854660] [26928] [DebugView refactor test line ALPHA]
ROW 2: [2] [1.20406020] [26928] [DebugView refactor test line BRAVO]
ROW 3: [3] [1.35871520] [26928] [DebugView refactor test line CHARLIE]
```

- All three known lines captured with the writer pid from buffer offset 0, the
  exact message, dense sequence numbers and the 150 ms gaps that match the writer.
- The seq 0 line is background debug output from an unrelated process, which just
  shows capture stays live across every source.

Geometry, config cleared, matched the original first-launch rect:

```
WINDOWRECT: 100,100 500x300
```

Toolbar light check, three empty-area samples of the `ToolbarWindow32` child:

```
TBPIXEL x=478 y=12: 240,240,240
TBPIXEL x=470 y=12: 240,240,240
TBPIXEL x=460 y=12: 240,240,240
```

The toolbar reads 240,240,240, so the three-edit dark-toolbar fix survives the
split. Capture, columns, geometry and the toolbar fix are all unchanged by the
refactor.

## Review fix pass (2026-11-22)

Rows from `.full-review\fix-index.md`, group G2, checked against `Dbgview64.exe` 4.90 in
IDA where behaviour was in question.

- **Elevation (D-H4).** DebugView runs asInvoker, like the original, whose manifest
  requests no level. Win32 capture of the user's own session needs no elevation.
  Global (session 0) capture and kernel capture need administrator rights in the
  original and are out of scope here.
- **Flood handling (2B.D-H1, Q-M17).** The reader no longer allocates and posts one
  message per line. It queues lines in `common\WorkerPost.h` `PostBatch` and posts one
  wake-up per batch, and the window adds the whole batch at once. The status bar is
  refreshed from a 100 ms timer instead of after every line. Before, a flood
  overflowed the window's 10,000-message queue and lines were lost: 20,000 sequenced
  lines gave 10,146 rows, 200,000 with depth 100,000 gave 11,604. After, 1,000,000 lines
  give 1,000,000 rows, and with depth 100,000 exactly the last 100,000 (900000 to
  999999), with the frame answering `WM_NULL` within 47 ms throughout.
- **History store (2B.D-H2).** `LineStore.h` keeps the rows in a deque with absolute
  sequence numbers and the view as a deque of those numbers, so trimming to the depth
  pops both fronts and never refilters. Before, every line past the depth erased the
  front of a vector and refiltered every row.
- **Filter (2B.D-M1).** The include, exclude and highlight fields are parsed into
  lower-cased pieces once per change, and each line is lower-cased into one reused
  buffer. The matching result is unchanged (checked against the old matcher on 20,000
  random pattern and line pairs).
- **Find (2B.D-L1).** Case-insensitive search runs over the stored text without copying
  each line.
- **Save (2B.D-M2).** Save streams rows through the shared UTF-8 writer and reports a
  failed write in a message box, where it reported success whatever happened. The
  bytes of a successful save are unchanged (checked against the old writer).
- **History warning (2B.D-L2).** History stays unbounded by default, as in the
  original. Past 1 GB of kept text the status bar adds `, history over 1 GB`. The
  original instead stops collecting when system memory use passes 90%, which is not
  reproduced.
- **Capture teardown (S-L26, B-L8).** The reader is a `std::jthread`. The stop event is
  first in the wait array, so a steady writer cannot starve it, and stop waits for the
  reader however long that takes, so the buffer is never unmapped under it.
- **Existing DBWIN objects (S-L6), disputed.** The finding asked to refuse to start when
  `DBWinMutex` already exists, "as the original reports". The original does not:
  `sub_140005710` calls `OpenMutexA` first and adopts an existing mutex, and never
  checks `ERROR_ALREADY_EXISTS` on the buffer or the events. A pre-created buffer also
  gives an attacker nothing new, since the section's DACL already lets any process in
  the session write a record with any pid (now stated in `Capture.h`, D-M14). Kept as
  the original.
- **Shared units.** EULA gate through `common\Eula.h` (A-M3) with the tool's existing
  checks (only `HKCU\Software\Sysinternals\DebugView`, only a `REG_DWORD`, the flag
  written when new). The original's gate `sub_140001EC0` also reads HKLM and HKCU
  `Software\Sysinternals` (`sub_140001780`) and writes on every accept, but its caller
  passes the app name through a function with no direct caller, so which key name it
  uses was not settled and the checks were left as they were. Settings through the
  shared `RegKey` (A-H1), copy through `common\Clipboard.h` (1A-L4), the toolbar erase
  through `LightToolbarFrame` (A-H1), the status text through `FormatW` (B-M3, the text
  never comes near the old 1,024-character cap). The Find dialog is freed when it fails
  to open (B-L12).
- **Build (B-M1, F0a-7).** The History dialog's up-down control is direct-initialised,
  and the project now builds in conformance mode with no `RewsPermissive` line left.
- **Win32 build (new, G2-N3).** The Win32 configurations embedded the x64 manifest,
  whose `processorArchitecture="amd64"` made the 32-bit binary fail to start with
  0xC000007B. They now embed `DebugView.Win32.manifest`, the same manifest with `x86`.
  The x64 manifest is unchanged.
- **CSV formula prefix (S-L9).** Not added, by the lead decision against new options.

Validation: `tests\DebugViewTests` (41 checks in Debug and Release for Win32 and x64 and
in Asan, plus the Analyze build), `tests\DebugViewTests\perf\flood.ps1` (one million
lines through the real capture, none missing with or without depth 100,000, worst
`WM_NULL` 16 ms), `tests\DebugViewTests\ui.cases.psd1` (500 x 300 and toolbar
240,240,240 for x64 and Win32). The GUI flood numbers above came from a probe that
drove the real frame on the hidden desktop with its Include filter seeded in the
registry and taken out again afterwards.

### Deliberate deviation (2026-11-22)

- A failed Save shows `Could not save <path> (error <n>).` where nothing was shown.
- Past 1 GB of history the first status bar part ends with `, history over 1 GB`.
