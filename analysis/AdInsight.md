# AdInsight (Insight for Active Directory)

Source-accurate C++20 plus WTL recreation of the Sysinternals AdInsight utility,
built as a focused core subset. Original binary `targets/sysinternals/ADInsight64.exe`
(internal name "Insight for Active Directory", version 1.2.0.0).

AdInsight captures the LDAP client API calls that processes make, by injecting a
hook DLL that intercepts the `wldap32.dll` LDAP functions and reports each call
back to the GUI. The main window is a report list of captured calls over a
detail pane.

## Reverse engineering findings (IDA idalib primary, from `ADInsight64.exe`)

Entry and bootstrap:
- `WinMain` loads `riched20.dll`, calls `WSAStartup`, `InitCommonControlsEx(0x3FFF)`,
  enforces a single instance by counting running `ADInsight.EXE` processes, loads
  26 animation bitmaps named `Anim1`..`Anim26` (162x60) for the capture animation,
  registers the main window class under a runtime GUID name with menu `LISTMENU`,
  accelerators `ACCELERATORS` and icon `APPICON`, plus helper classes
  `ChicoSplitterWClass`, `ChicoRelatedSplitterWClass` and `BALLOON`.
- The main window is created with `CreateWindowExW` style `0x10CF0000`
  (`WS_VISIBLE` plus `WS_OVERLAPPEDWINDOW`), window name `ADInsight`, at the rect
  loaded from the config (default system placement on first run).
- Command-line switches recovered: `-q`, `-o` (turn off capture), `-t`, `-run32`,
  `-s`, `-e`, `-d`, `-fps`, `-f <TraceFile>`, `-fi <IncludeString>`,
  `-fe <ExcludeString>`, `-?` (help), plus `-accepteula` and `/accepteula`.
- The recreation reconstructs `-o` and `-accepteula` (both spellings), adds
  `-inject <pid>` for validation, which the original does not have, and ignores
  every other switch.

EULA and registry (function `sub_140002F60`):
- The license key is formed as `Software\Sysinternals\%s` with the app name
  `ADInsight`, so acceptance is stored at
  `HKCU\Software\Sysinternals\ADInsight`, value `EulaAccepted` (REG_DWORD 1). The
  check (`sub_1400036C0`) also honours `EulaAccepted` under HKLM and HKCU
  `Software\Sysinternals`. The
  config save path uses both `Software\Sysinternals\AdInsight` and
  `Software\Sysinternals\ADInsight` spellings, which refer to the same key because
  the registry is case insensitive.

Hook DLL extraction and interface (function `sub_14000F270`):
- The hook DLL is embedded as a resource of type `BINRES`, id `1170`.
- On the first capture the GUI builds `<temp>\ADInsightDll.dll`, deletes any old
  copy, extracts the resource with `FindResourceW` and `LockResource`, writes it,
  then calls `MoveFileExW(..., MOVEFILE_DELAY_UNTIL_REBOOT)` to remove it on the
  next reboot, and `LoadLibrary`s it.
- The GUI resolves four exports: `AdmonTraceInit`, `AdmonMonitorStart`,
  `AdmonMonitorStop` and `AdmonPingDLL`. `AdmonTraceInit` sets up the shared trace
  buffers, `AdmonMonitorStart` and `AdmonMonitorStop` toggle capture, and
  `AdmonPingDLL` is a heartbeat.

Injection:
- The GUI imports `SetWindowsHookExW` and `UnhookWindowsHookEx`. The all-process
  mechanism is a global Windows hook that maps the DLL into processes, so a new or
  running process that uses `wldap32` gets the DLL loaded and its LDAP imports
  intercepted.

IPC (functions `sub_14000EE70` server and the controller window `sub_14000FB20`):
- A named pipe `\\.\pipe\ADInsightPipe` is created by the GUI with
  `CreateNamedPipeW` (`PIPE_ACCESS_DUPLEX` plus `FILE_FLAG_OVERLAPPED`, message
  mode, one instance). The GUI reads records and posts them to the window with
  `PostMessageW(hwnd, 0x402, 0, record)`. Status messages use `0x40C` and `0x40D`.
- The controller window also drives a command and response channel for exclusion
  lists, process info and filtering.

Operation decode (function `sub_140014DC0`, large):
- The GUI formats the captured raw arguments into human-readable operation names,
  decoding `LDAP_SCOPE_BASE`/`ONELEVEL`/`SUBTREE`, `LDAP_AUTH_SIMPLE`/`NTLM`/
  `SSPI`/`DIGEST` and the rest, `LDAP_MOD_ADD`/`DELETE`/`REPLACE`, and field names
  such as `DistinguishedName`, `Message` and `ResultMessage`.

Main list columns (from a reference capture of the original, whose image was not
kept):
`ID | Process | Request | Domain Controller | User | Input | Output | Result | Duration`,
over a detail pane with columns `Parameters | In/Out | Value`.

## What the recreation reproduces (core)

GUI exe `AdInsight.exe` (WTL, x64):
- Embedded manifest matched exactly to the original with `mt.exe`: identity
  "Insight for Active Directory" 1.2.0.0, **asInvoker** (not requireAdministrator),
  comctl32 v6 dependency, the same description and `dpiAware`.
- EULA gate on `HKCU\Software\Sysinternals\ADInsight\EulaAccepted` with
  `-accepteula` and `/accepteula`, plus the suite-level fallback.
- Single-instance guard counting `AdInsight.exe`.
- `WS_OVERLAPPEDWINDOW` main window, light mode via `PinToLightMode` and the
  three-edit toolbar-light fix (`PinToolbarLight`, `WM_ERASEBKGND`, `FillFrameBtnFace`).
- Toolbar, status bar, the main report list with the original's column set, a
  detail pane, a draggable splitter, autoscroll, find, clear, copy, save, font and
  always-on-top, and the About box.
- Capture Start drops and loads the embedded hook DLL, opens the
  `\\.\pipe\ADInsightPipe` server and arms the DLL through `AdmonTraceInit` and
  `AdmonMonitorStart`, exactly as the original does. Capture is on by default
  unless `-o`.
- A targeted `File -> Inject into Process...` menu item, and a headless
  `-inject <pid>` path for validation, that places the hook DLL into one process
  by id with `CreateRemoteThread(LoadLibraryW)`.

Hook DLL `ADInsightDll.dll` (x64):
- Exports `AdmonTraceInit`, `AdmonMonitorStart`, `AdmonMonitorStop` and
  `AdmonPingDLL`, matching the original's resolved names.
- When mapped into a process it patches that process's import address table for a
  core set of `wldap32` functions and reports each call over the named pipe. The
  hooked set is `ldap_initW`, `ldap_connect`, `ldap_simple_bind_sW`,
  `ldap_bind_sW`, `ldap_search_sW`, `ldap_search_ext_sW`, `ldap_result`,
  `ldap_get_valuesW` and `ldap_unbind`.
- Each call is logged on entry (request phase) and on return (response phase) with
  the LDAP result code and a duration measured with `QueryPerformanceCounter`, so
  the GUI pairs them by sequence number.
- The embedded DLL is the one built for the same configuration, carried as the
  GUI's `BINRES` resource id `1170`. The project stages it in `$(IntDir)hook\`
  before the resource compile (see Build).

## Security

- The bind password is never captured, logged or forwarded. The
  `ldap_simple_bind_sW` and `ldap_bind_sW` hooks record only the bind DN and the
  auth method, not the credential.
- Validation used only a benign test client making synthetic calls against the
  dummy target `localhost:389` (nothing listening) with placeholder values. No
  real directory, no real credentials, no production identity server.
- The hook DLL was placed only into the test process spawned for validation, by
  its PID. It was never injected into any system, third-party or production
  process, and no kernel driver is involved. The all-process global-hook path is
  stubbed (see out of scope).

## Validation (synthetic only)

Tiny test client `test/ldaptest.cpp` makes a loop of `ldap_initW`,
`ldap_connect`, `ldap_simple_bind_sW` (placeholder DN and placeholder password),
`ldap_search_sW` and `ldap_unbind` against `localhost:389`. The harness was a
scratch script that was not kept. Its steps were:
1. Launched `AdInsight.exe -accepteula` (capture auto-on, pipe server up).
2. Spawned `ldaptest.exe`, read its PID.
3. Ran `AdInsight.exe -inject <pid>` to place the hook DLL into the test process.
4. Confirmed the GUI captured the calls.

Results (the screenshot was not kept, the values below are what it showed):
- Captured rows read through the listview: **9** calls, each from `ldaptest.exe`
  with the correct `Request` (`ldap_search_sW`, `ldap_initW`, `ldap_connect`,
  `ldap_simple_bind_sW`, `ldap_unbind`), the `Domain Controller` host for the
  connect calls, the bind DN under `User`, the parameters under `Input`, and the
  `Result` and `Duration`. The bind row shows the DN and the method only, no
  password.
- Toolbar `ToolbarWindow32` empty area sampled at RGB **240,240,240** (light,
  matching the original).
- Main window geometry `1920 x 1023`, the same default size the original opens at
  on this display.
- About box renders the exact credit line and `Author: 0xntpower`.
- Column layout matches the original one for one.

### Re-validated after the MainFrame.cpp split (2026-11-18)

The refactor that moved the `CMainFrame` method bodies out of `MainFrame.h`
(1001 lines) into a new `MainFrame.cpp`, leaving the header at declarations
only, is behaviour-preserving. Both x64 configurations (Debug and Release)
rebuild clean through `AdInsight.vcxproj`, which builds and embeds the hook DLL
first. The synthetic harness was re-run against the rebuilt Release GUI:
- Launched `AdInsight.exe -accepteula`, spawned `ldaptest.exe`, then ran
  `AdInsight.exe -inject <pid>` on that benign client.
- The GUI captured **8** rows, every one from `ldaptest.exe`, with the correct
  `Request` (`ldap_initW`, `ldap_connect`, `ldap_simple_bind_sW`,
  `ldap_search_sW`, `ldap_unbind`), `localhost` as the `Domain Controller` on
  the connect call, the bind DN under `User`, and the parameters under `Input`.
- The bind row records only the DN and `Method: LDAP_AUTH_SIMPLE` with
  `Credentials: (present)`. A read of every captured cell confirms the test
  client's placeholder password never appears.
- Toolbar `ToolbarWindow32` empty area (child of the frame, found with
  `FindWindowExW`) sampled at RGB **240,240,240**.
- Main window geometry **1920 x 1023**, the same default size documented above.

## Build

VS 2022 Community MSBuild, PlatformToolset v143, `stdcpp20`, Unicode, static CRT.
All configurations build clean:
- `AdInsightDll.vcxproj` (DynamicLibrary) Debug and Release.
- `AdInsight.vcxproj` (Application) Debug and Release.
- `test/ldaptest.vcxproj` (console validation client) Debug and Release.

`AdInsight.vcxproj` references `AdInsightDll.vcxproj` and both are in
`sysinternals.sln`. Build one configuration of the GUI and the DLL for that
configuration is built first, then staged into `$(IntDir)hook\ADInsightDll.dll` by
the `RewsStageHookDll` target, where rc.exe finds it through the resource include
path. Nothing is copied into `res\`, so a stale or planted DLL there cannot be
embedded (O-M6, since 2026-11-22). Before, a post-build step copied whichever DLL
was built last into `res\`, and a Debug GUI could embed a Release DLL.

## Out of scope (stubbed and documented)

- **System-wide auto-injection** into all running and newly started processes. The
  original installs a global `SetWindowsHookEx`. The recreation keeps `AdmonMonitorStart`
  and `AdmonMonitorStop` as the capture toggle and uses targeted `CreateRemoteThread`
  injection into one benign process for validation. The all-process path is not
  armed, for safety.
- **Injection into protected or system processes.** Not attempted.
- **Exhaustive per-operation attribute decode.** The recreation decodes a core set
  (scope, auth method, base, filter, DN, host, port). The original's full decode and
  its `Parameters | In/Out | Value` detail list are not reproduced. The recreation
  uses a single detail pane instead.
- **Save and compare trace file format.** Save writes a readable tab-separated
  export rather than the original's binary trace format. Load and compare are not
  reproduced.
- Filtering (process and class), column selection, and the multi-window
  `New Window` are present as menu items and stubbed.

## Hook DLL extraction hardened (2026-11-22)

Deliberate deviation for safety, no visible change. `ExtractHookDll` reused any `%TEMP%\ADInsightDll.dll` whose size matched, and capture starts at launch, so an elevated AdInsight loaded and injected a DLL that any same-user process could plant. It now returns a `HookFile`. The file is reused only when its bytes equal the embedded resource, a freshly written copy is read back and compared, and the file stays open with write and delete sharing denied for the life of the GUI (or of the `-inject` run). Loads and injection use the locked handle's final path, so a link swapped in afterwards cannot redirect them.

Validated with the Release build and `-inject 999999`, where extraction runs and the injection fails harmlessly. A same-size impostor is replaced with the real DLL, an identical copy is reused, and an impostor held open by another process is unlinked and replaced, with the holder left on the old file.

## Review fix pass (2026-11-22)

Rows from `.full-review\fix-index.md`, group G2, checked against `ADInsight64.exe` in IDA
where behaviour was in question. Every run used only the benign `ldaptest` client
against `localhost:389`, where nothing answers.

- **Pipe server (S-M2).** `PipeServer.h` (moved out of `MainFrame.h`) creates each
  instance with `FILE_FLAG_FIRST_PIPE_INSTANCE`, one instance as in the original,
  `PIPE_REJECT_REMOTE_CLIENTS`, and a protected DACL for the token owner and SYSTEM
  only. A process that created `ADInsightPipe` first now makes capture fail with
  `Could not create the capture pipe \\.\pipe\ADInsightPipe. Another program may
  already be using it.` instead of sharing the name (tested with a second server).
- **Pipe client (S-M2).** The hook DLL opens the pipe at identification level
  (`SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION`) and sends records only when
  `GetNamedPipeServerProcessId` is the process that armed it. The GUI's own copy is
  armed by `AdmonTraceInit`. An injected copy is armed by a new export,
  `AdmonSetServer`, which the injector runs in the target with the GUI's pid. The
  headless `-inject` path arms it with the pid of the running AdInsight window, or
  leaves it unarmed when none runs.
- **Injector (S-M26, B-L3).** A remote thread that does not end within the wait is
  left alone with its memory, `STILL_ACTIVE` is never taken for a module, and the
  load is confirmed by finding the DLL in the target with `EnumProcessModulesEx`. The
  handles are `rews::UniqueHandle`.
- **Hook install (S-M27).** `DllMain` starts a thread that installs the hooks, through
  `InitOnceExecuteOnce`, so `LoadLibrary` and the module walk never run under the
  loader lock, and the install runs once whether that thread or `AdmonTraceInit` comes
  first.
- **Long arguments (S-M15).** Every hook formats its detail with
  `_snwprintf_s(..., _TRUNCATE, ...)`, so a long DN or filter is cut instead of ending
  the monitored process.
- **Records (S-L1, I-L1, Q-M17, B-L8).** The server terminates every text field of a
  record before the window sees it (tested with unterminated fields, a wrong magic
  and a short message). Records reach the window in batches through
  `common\WorkerPost.h`, with no heap copy per record. The list is owner-data over the
  stored rows, and a request's index entry goes once its response arrives. The server
  thread is a `std::jthread`.
- **Embedded hook DLL (O-M6, A-M10).** See Build. The staged and embedded bytes were
  checked equal for Release x64 (146,432 bytes).
- **Shared units.** EULA gate through `common\Eula.h` (A-M3) with the original's checks
  from `sub_1400036C0` (HKLM and HKCU `Software\Sysinternals`, then the per-tool key,
  any nonzero value, written on every accepted run). Before, HKLM was not read.
  Settings through the shared `RegKey`, the toolbar erase through `LightToolbarFrame`
  (A-H1).

Validation:

- `tests\AdInsightTests` (Debug, Release and Asan pass, the Analyze build is clean):
  record termination, the owner and SYSTEM SDDL, the pipe server against hostile
  records and a second server, the injector refusing a missing process.
- `tests\AdInsightTests\integration.ps1`: a same-size impostor at
  `%TEMP%\ADInsightDll.dll` is replaced with the embedded bytes by `-inject 999999` and
  never loaded (T-H3), and ldaptest injected through the tool's injector reports
  `ldap_initW`, `ldap_connect`, `ldap_simple_bind_sW`, `ldap_search_sW` and
  `ldap_unbind` with `Credentials: (present)` and never the placeholder password
  (T-L2).
- GUI on the hidden desktop, previous build against this one, with ldaptest injected
  by `-inject <pid>`: the same 7 rows, operation, user, result and input cells
  identical. Frame 1920 x 1023 and toolbar 240,240,240 for both with the settings key
  cleared.

## Deviations

- 2026-11-22: capture reports a pipe that another process created first (new message
  box) instead of sharing it, and the hook DLL reports only to the process that armed
  it. The `AdmonSetServer` export is new.
- 2026-11-22, earlier the same day: the extracted hook DLL is reused only when its
  bytes match and stays locked (see "Hook DLL extraction hardened").
- Earlier: the out-of-scope items listed above.
