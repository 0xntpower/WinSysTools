# Architecture

How the WinSysTools tree is put together. The per-tool detail is in `analysis/<Tool>.md`, the step-by-step pipeline in `analysis/RECONSTRUCTION-GUIDE.md`, the test lanes in `tests/README.md`.

## Tool families

48 tools in three families. Each tool is one project under `src/<Tool>/`, built to the original's EXE name for the platforms the original shipped.

| Family | Tools | Solution | Reference implementation |
|---|---|---|---|
| NirSoft GUI, WTL (18) | CredentialsFileView, FileTypesMan, HeapMemView, iconsext, MIMEView, OfficeIns, OutlookAttachView, PreviousFilesRecovery, ProductKeyScanner, rdpv, ShadowCopyView, SimpleProgramDebugger, SimpleWMIView, smsniff, SniffPass, TaskSchedulerView, VNCPassView, WinUpdatesView | `rews.sln` | CredentialsFileView |
| Sysinternals GUI, WTL (9) | ADExplorer, AdInsight (with the `AdInsightDll` hook DLL and the `ldaptest` client), Autologon, Autoruns, DebugView, ProcessExplorer, RamMap, VMMap, WinObj | `sysinternals.sln` | WinObj |
| Sysinternals console (21) | AdRestore, Coreinfo, LiveKd, LoadOrder, NTFSInfo, ProcDump, Strings, Whois, and the 13 PsTools: PsExec, PsFile, PsGetSid, PsInfo, PsKill, PsList, PsLoggedOn, PsLogList, PsPasswd, PsPing, PsService, PsShutdown, PsSuspend | `sysinternals.sln` | PsGetSid with PsList |

Platforms follow the originals: 26 projects are x64 only, 3 are Win32 only (iconsext, rdpv, VNCPassView), 19 build both (MIMEView, DebugView, AdRestore, Coreinfo, Strings, Whois and the 13 PsTools). Both solutions define Debug and Release for Win32 and x64 and map each project only to the platforms it has. `ldaptest` is in no solution and is built by `tests\build-matrix.ps1`.

### Layering inside a tool

NirSoft GUI tools:
- `<Tool>.cpp`: `wWinMain`. Pins light mode, parses the original's switches (`/s*` save and quit, `/cfg`, `/nosaveload`, `/deleteregkey`, and the added `/selftest` where there is one), then runs the frame.
- `MainFrame.h` and `MainFrame.cpp`: the WTL frame, an owner-data list view over the records, the toolbar and status bar from the original's resources, the menus and dialogs from the extracted `.rc`.
- An enumerator or engine (`*Enumerator.cpp`, `*Scanner.cpp`, `CredFile.cpp`, `Packet.cpp` and so on) that produces named record structs and knows nothing about the window.
- `Export.cpp`: the save formats (text, tab, tabular, comma, HTML, vertical HTML, XML, and JSON where the original has it).
- `Config.h`: the settings, in `<Tool>.cfg` beside the exe through `CfgIni.h` for most tools, or in the original's registry key through `RegKey.h`.
- `Columns.h`: the column table (titles, widths, order), and `res/`: the original's resources.

Sysinternals GUI tools have the same frame and engine split, plus the EULA gate (`common/Eula.h` with the tool's keys as data) in the entry point, and settings where the original keeps them: `HKCU\Software\Sysinternals\<Tool>` for most, `HKCU\Software\MSDART\Active Directory Explorer` for ADExplorer, `%LOCALAPPDATA%\Sysinternals\WinObj.ini` for WinObj. Engines that mirror NT structures use `common/NtDefs.h` or keep a local copy with `static_assert` sizes.

Console tools: `<Tool>.cpp` holds the entry point. The ANSI originals are rebuilt as `wmain` calling `rews::RunAnsiMain`, which narrows the arguments without best fit and refuses one the ANSI code page cannot hold. The command line, the engine and the output each sit in their own unit. The 13 PsTools share `common/PsTools.h` for the banner, the EULA prompt, `-accepteula` and `-nobanner`, the `\\computer`, comma-list and `@file` targets, `-u` and `-p` credentials and the remote connect, the helper-pipe open flags and `PrintSystemError`.

Threading: the frame thread owns every window. A scan that can take time runs on a worker (Autoruns' scan, Process Explorer's Find, DebugView's capture reader, AdInsight's pipe server, SimpleWMIView's query) and hands its results to the frame through `common/WorkerPost.h`: `PostOwned` for one result, `PostBatch` for a stream, `CancelSource` for a Stop button. A `std::unique_ptr` is released only after a successful `PostMessage`, so nothing leaks when the window is gone.

What stays local on purpose: each tool's `Export.cpp`, `Config.h` and `Columns.h` hold the fidelity-bearing content (column tables, report layouts, value names, CLI grammar, banners), so those copies are deliberate. The mechanics under them (escaping, checked writes, registry and INI access, the columns dialog) come from `src/common`. FileTypesMan still carries its own `RegKey.h`.

## Shared units in `src/common`

All header-only and opt-in. None defines `WIN32_LEAN_AND_MEAN`, so including one never changes what `windows.h` declares in a tool.

| Header | What it gives a tool |
|---|---|
| `AnsiArgs.h` | `RunAnsiMain(argc, wargv, AnsiMain)`: narrows `argv` with `WC_NO_BEST_FIT_CHARS` and refuses an unrepresentable argument with exit 1 |
| `ByteReader.h` | bounds-checked reads over a byte span (`At<T>`, `Slice`, `From`), every read past the end is `std::nullopt`. Use it for every untrusted parser |
| `CfgIni.h` | the `<Tool>.cfg` store the NirSoft tools use, its blob format, `/cfg` path resolution |
| `Clipboard.h` | `CopyTextToClipboard` with every step checked, and `Privacy::Secret` to keep a copied secret out of clipboard history and cloud sync |
| `ColumnsDlg.h` | `CColumnsDlgT`, the Choose Columns dialog over a tool's column table |
| `ComInit.h` | COM init guard that uninitialises only after a successful init |
| `DllSearch.h` | `HardenDllSearch()` and `AddSystemDllDirectory()`, which limit bare-name loads to System32 and named subfolders |
| `Escape.h` | HTML, attribute, XML and CSV escaping for wide and narrow text, the C0 drop for XML, and the narrow-first ANSI escapers |
| `Eula.h` | the descriptor-driven Sysinternals EULA gate |
| `FileOut.h` | `WriteAll`, `FlushOk`, the streaming `Utf8FileWriter`, link-safe `CreateTempReport`, and `TempReportList` to delete the secret tools' reports at exit |
| `Format.h` | `FormatW` and `FormatA`, sized with `_vscwprintf`, in place of fixed-buffer `wsprintfW` |
| `LightToolbarFrame.h` | CRTP mixin with the erase half of the light-toolbar fix |
| `NtDefs.h` | NT structures with x86 and x64 size `static_assert`s and a `QuerySystem` loop sized from the reported length |
| `PsTools.h` | the PsTools front end described above |
| `RegKey.h` | the shared registry wrapper on `RegGetValueW`, with explicit `ExpandSz` and `DwordFrom` options |
| `ScanResult.h` | `[[nodiscard]] ScanResult<T>` with items, error and the failing step, so a status bar can say why a list is empty |
| `UiUtil.h` | `PinToLightMode`, `PinToolbarLight`, `FillFrameBtnFace`, `LoadToolbarImageList` |
| `UniqueHandle.h` | `unique_ptr`-style owners for handles, files, registry keys, modules and `LocalAlloc` memory |
| `Version.h` | `PRODUCTVERSION`, commit and comment strings for a tool's `.rc` from build-time defines, `FILEVERSION` stays the original's |
| `Wipe.h` | `SecureWipe` and `WipeOnExit` for password copies |
| `WorkerPost.h` | the worker-to-frame hand-off described above |

`tests/CommonTests` checks every unit against outside answers.

## Build

- `Directory.Build.props` pins the Windows SDK to 10.0.26100.0, selects the x64 host tools, sets the Spectre libraries for Release, and points `WtlIncludeDir` at the vendored `third_party/wtl/include` (WTL 10.0.10320, MS-PL). `RewsBuildRoot`, when set, moves every output and intermediate folder under one root, which `tests\build-matrix.ps1` and `tests\run-tests.ps1` use.
- `Directory.Build.targets` applies the compiler and linker policy to every project. Every configuration: `/W4 /WX`, `/permissive-`, `/sdl`, `_WIN32_WINNT` and `WINVER` 0x0A00, `/utf-8`, ASLR, DEP, CET shadow stack and `/DEPENDENTLOADFLAG:0x800`. Release adds CFG, Spectre, high-entropy ASLR and EH continuation metadata on x64, `/O2 /Ob3 /GL /LTCG`, the static CRT and `/Brepro`. No project carries an opt-out (`RewsPermissive`, `RewsCrtDeprecated`, `RewsDisableWarnings`).
- `RewsCheckToolchain` fails a WTL project early when the toolset has no ATL (the VS 2026 MSBuild) or the WTL headers are missing.
- Runtime DLL loads: `/DEPENDENTLOADFLAG` covers the static imports only. A tool that loads a DLL by bare name at run time and is run elevated or with admin rights calls `HardenDllSearch()` first (OutlookAttachView, PreviousFilesRecovery, PsShutdown, ShadowCopyView, SniffPass, smsniff). The README lists every runtime dependency.
- AdInsight builds `AdInsightDll` as a project reference and embeds the copy built for the same configuration, staged under `$(IntDir)hook\`, never a file in the source tree.
- Manifests: NirSoft tools embed the original's manifest from the extracted `.rc`, the Sysinternals GUI tools a `<Tool>.manifest` beside the project, the console tools the linker's default. The guide's Conventions list the exceptions.

## Tests

`tests/` holds the test layer. Nothing in it changes a shipped binary or a tool's command line, every program runs through quietrun on a hidden desktop, and every input is synthetic.

| Lane | Script | Where it runs |
|---|---|---|
| Build gate | `tests\build-matrix.ps1`: every configuration of every `src` project, warnings as failures, then `check-hardening.ps1` over every binary | CI and local |
| Repo guard | `tests\check-sensitive.ps1`: forbidden file types, binaries, product keys, DPAPI and RDP blobs, user-profile paths in the index | CI, the `.githooks` hooks, local |
| Unit tests | `tests\run-tests.ps1`: one `<Tool>Tests` project per tool (tool sources compiled directly, outside oracles in `tests/common/Oracles.h`, hostile inputs on `GuardedBuffer`, export checks), the shipped `/selftest` smoke checks, the integration scripts | CI (non-elevated), local with `-Elevated` for smsniff and SniffPass |
| Regression | `tests\regress.ps1` with the cases in `regress.cases.psd1` and `tests\<Tool>Tests\regress.cases.psd1`: original against rebuild on the same input | local only, needs `REWS_TARGETS`. The pre-push hook runs it when that is set |
| GUI | `tests\gui\ui-loop.ps1`: window geometry and the toolbar pixel, original against rebuild | local |
| Integration | `tests\integration\PipeSquat`, `tests\integration\DllPlant`: the helper-pipe squatter and the planted-DLL harness | through `run-tests.ps1` |
| Performance | `tests\perf\run-perf.ps1`: Release-only probes with recorded budgets | local |
| Static analysis | `tests\run-tidy.ps1` | local |

The originals, the elevated cases and the VM cases stay local. The VM lane (PsShutdown, LiveKd, junction cases, the sensitive tools on seeded data) runs in the Hyper-V VM `WinLab Clean Baseline - (14/03/2026 - 19:52:45)`, which is unusable at the moment because its current disk is missing.

## Elevation and data sensitivity

Every tool appears once in the level table.

| Level | Tools |
|---|---|
| `requireAdministrator` manifest | Autologon, FileTypesMan, PreviousFilesRecovery, RamMap, ShadowCopyView, SniffPass, smsniff |
| asInvoker, checks for elevation at run time and stops without it | LiveKd |
| asInvoker, often run elevated for complete data | AdInsight, ADExplorer, Autoruns, DebugView (global and kernel capture need admin), ProcessExplorer, VMMap, WinObj (offers Run As Administrator from inside, as the original) |
| asInvoker | MIMEView, ProductKeyScanner, AdRestore, Coreinfo, LoadOrder, NTFSInfo (the raw volume handle needs admin), ProcDump, Strings, Whois, and the 13 PsTools (some commands need admin on the target) |
| No `trustInfo` in the manifest, so effectively asInvoker | CredentialsFileView, HeapMemView, iconsext, OfficeIns, OutlookAttachView, rdpv, SimpleProgramDebugger, SimpleWMIView, TaskSchedulerView, VNCPassView, WinUpdatesView |

The manifests without `trustInfo` are the originals' own, extracted into the `.rc`. A 32-bit process with no `trustInfo` runs with UAC file and registry virtualization, so the Win32-only iconsext, rdpv and VNCPassView get it, as their originals do. The x64 tools in that row do not.

| Sensitivity | Tools | Rule |
|---|---|---|
| Surfaces secrets or personal data | CredentialsFileView (credentials), OutlookAttachView (mail), ProductKeyScanner (product keys), rdpv and VNCPassView (passwords), SniffPass (passwords), smsniff (packet data) | never run on real data for testing, synthetic or published vectors only, crop screenshots to the top strip. CredentialsFileView, ProductKeyScanner, rdpv, SniffPass and VNCPassView copy with `Privacy::Secret` (no clipboard history or cloud sync) and delete their temp HTML reports at exit |
| Writes outside its own settings | the Sysinternals tools' `-accepteula` (the real `HKCU\Software\Sysinternals\<Tool>` key), Autologon (the logon settings and the LSA secret), FileTypesMan (file associations), PsPasswd, PsShutdown, PsKill, PsSuspend, PsService (act on the target) | validate on synthetic objects or in the VM, never on real accounts, services or associations |

## Recorded facts with no code change

- Ten `Config.h` files (CredentialsFileView, OutlookAttachView, PreviousFilesRecovery, ShadowCopyView, SimpleProgramDebugger, SimpleWMIView, smsniff, SniffPass, TaskSchedulerView, WinUpdatesView) take `std::abs` of the stored `Sort` value to get the column. `std::abs(INT_MIN)` is undefined behaviour, but every consumer checks the column index against the table size before use, so a hostile config cannot index out of range (I-4).
