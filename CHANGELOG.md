# Changelog

Cross-cutting changes, newest first. Each tool's own history, validation evidence and deviations are in `analysis/<Tool>.md`. The deviation index at the end of the 2026-11-22 entry links every tool's deviation sections, and later entries add to its rows.

## 2026-12-20: CI passes on hosted runners

`ci` had failed on every run since the first push. PR #4 fixes each cause the runner logs showed.

- Fixtures that `.gitignore` kept out of git (the MIMEView, SimpleWMIView, TaskSchedulerView and WinUpdatesView `.cfg` and `.txt` files) moved to `tests/fixtures` and load through `FixturePath`.
- The test lane holds on the Windows Server 2022 runners, which run elevated with SeDebugPrivilege enabled, hand children a low priority class and have no mail client.
- ProcDump `-e` failed on runners whose CPUs enable CET and AVX-512 state: dbghelp copies the full extended context length from the exception's context record, and the context sat near the top of the stack. It now starts a zeroed buffer of that length ([note](analysis/ProcDump.md#exception-context-on-xstate-hosts-2026-12-20)).
- Both codeql-action steps run the same version, and Dependabot bumps them in one PR.

## 2026-11-22: full code review and fix pass

A full review of the repository (code quality, architecture, security, performance, testing, documentation, best practices, CI) and the fixes it led to. Seven security and correctness fixes landed on `main` during the review (`419804c` to `70788b5`). The rest is on the `review-fixes-2` branch: the shared base (`bd375f2` to `f3651ac`), one commit per tool, then this documentation and CI pass. Visible changes are recorded as dated deliberate deviations in each tool's note and indexed below.

### Security
- VNCPassView decodes real VNC passwords again: the d3des key is bit-mirrored and checked against the published "Secure!" vector (`419804c`).
- Runtime DLL loads in the elevated tools are limited to System32 (`HardenDllSearch()`, `78e50a3`). Every binary, Debug included, resolves its static imports from System32 only.
- AdInsight no longer loads a planted hook DLL from `%TEMP%` (`f6c4b84`), embeds the hook DLL built with it, refuses a squatted trace pipe and reports only to its own window.
- The PsTools open their helper pipes at identification level (`67aac55`) and refuse short, forged or late helper replies (PsKill, PsSuspend, PsShutdown, PsGetSid). PsKill never kills a reused PID.
- LiveKd no longer runs a `kd.exe` from the current folder or `C:\debuggers` (`f158a8f`), refuses links on the way to the dump, protects the symbol folder and uses https for symbols.
- OutlookAttachView keeps attachment saves inside the chosen folder (`70788b5`). ShadowCopyView, PreviousFilesRecovery and Strings no longer follow junctions out of the tree they copy or scan. ProcDump and LiveKd create dumps link-safe with a protected DACL.
- Untrusted parsers are bounded: iconsext's group-icon parser, PsLogList's event records, smsniff's `.ssp` reader, Whois referrals, replies and waits, the PsGetSid helper reply.
- Secrets: password copies are wiped, the five secret tools keep copies out of clipboard history and delete their temp HTML reports at exit, every temp report is created link-safe, CredentialsFileView never raises a DPAPI prompt.
- Autologon refuses the silent plaintext fallback and deletes the LSA secret on disable. PsExec refuses `-u` with `-l`. ADExplorer and AdRestore ask for signed binds. SimpleProgramDebugger quotes the launch path. Autoruns resolves images and starts `regedit` and `explorer` by full path.
- The ANSI-main console tools refuse an argument the ANSI code page cannot hold, instead of best-fit mapping it. AdRestore, PsLogList and Whois print C0 controls from untrusted text as `.`.
- `src/VMMap/res/TRACEDLL.bin`, a Microsoft-signed original, was removed from the tree (`bd375f2`). It stays in published history.

### Fidelity and correctness
- Layouts and data now match the originals where they did not: OfficeIns HTML and XML, TaskSchedulerView sorting, layouts and JSON escaping, WinUpdatesView URLs, sort and vertical HTML, SimpleWMIView number formatting and layouts, FileTypesMan UTF-16 exports, VNCPassView exports, rdpv's export engine, SniffPass's parser on edge input, smsniff's lower pane limits, LoadOrder's banner position, Whois's refused-connection text.
- Settings back where the originals keep them: WinObj (`%LOCALAPPDATA%\Sysinternals\WinObj.ini`, 2 second refresh) and ADExplorer (`HKCU\Software\MSDART\Active Directory Explorer`).
- Exit codes match the originals or report failure: PsList, PsGetSid, PsExec (target fold), ProcDump, Autologon, PsService and TaskSchedulerView (exit 1 on failed actions), the PsTools `@file` paths.
- Defects fixed: PsShutdown's x86 reason list overflow, PsKill's Win32 build, ProductKeyScanner's uninitialised decoder offset, Coreinfo and PsInfo registry reads, NTFSInfo message inserts, the PsLoggedOn null-buffer retry loop, PsLogList clearing after a failed read, the MIMEView toolbar colour, CredentialsFileView's malformed XML.

### Errors that used to be silent
- Failed saves and exports are reported in every tool that writes files (checked writes through `FileOut.h`).
- Scan errors show in the status bar where the tool has one, instead of an empty list (Process Explorer, WinObj, ShadowCopyView, CredentialsFileView, HeapMemView, MIMEView).
- Failed actions show an error (Process Explorer kill, suspend and priority, FileTypesMan association changes, DebugView save, Autologon cleanup).

### Performance
- Process Explorer stops rebuilding the lower pane every tick and runs Find on a cancellable worker. DebugView loses no lines under a flood. Autoruns scans on a worker with icon and signature caches. VMMap caches the device map. smsniff views by index. HeapMemView reads blocks in batches. OutlookAttachView opens only messages with attachments, as the original. PreviousFilesRecovery sets up VSS once per scan. Strings and LoadOrder buffer their output.

### Build
- WTL 10.0.10320 vendored in `third_party/wtl` (MS-PL), so a clean clone builds with no setup (`beb1ee4`).
- `Directory.Build.props` pins the SDK, the host tools, the Spectre libraries and `WtlIncludeDir`. `Directory.Build.targets` sets `/W4 /WX /permissive- /sdl` and the link mitigations for every configuration, CFG, Spectre and `/Brepro` for Release, and a toolchain check that fails early without ATL or WTL.
- `sysinternals.sln` gained the Win32 configurations. Every per-project opt-out the policy started with is gone.

### Repo guards
- `tests\check-sensitive.ps1` with `tests\allowed-keys.sha256`, the `.githooks` pre-commit and pre-push hooks (not active until `core.hooksPath` is set), `.gitattributes` for line endings and the UTF-16 `.rc` files, and `.gitignore` patterns for exports, captures and dumps.

### Tests
- A test layer under `tests/` (`2eee256`): one test project per tool compiling the tool's own sources, outside oracles (CNG DES, DPAPI, Windows Base64), hostile-input buffers, export checks, the original-against-rebuild regression runner, the pipe squatter and planted-DLL harnesses, the GUI geometry probe, a Release-only performance lane and quietrun, which runs every program on a hidden desktop and reports every dialog.

### Shared code
- `src/common` gained 17 header units (`f3651ac`): `AnsiArgs`, `ByteReader`, `Clipboard`, `ColumnsDlg`, `ComInit`, `Escape`, `Eula`, `FileOut`, `Format`, `LightToolbarFrame`, `NtDefs`, `RegKey`, `ScanResult`, `UniqueHandle`, `Version`, `Wipe`, `WorkerPost`. `PsTools.h`, `CfgIni.h` and `UiUtil.h` were hardened. The tools moved onto them as each was fixed. `ARCHITECTURE.md` lists what each one does.

### Documentation and CI
- `README.md`, `CLAUDE.md` and the guide corrected (the repo is public, the vendored WTL, the build policy, the validation rule), `ARCHITECTURE.md` and this file added.
- `.github/workflows/ci.yml` (guard, build matrix with the hardening check, unit tests, an advisory format check on changed lines), `.github/workflows/codeql.yml` and `.github/dependabot.yml` for the pinned actions.

### Deviation index

"This pass" links the tool's review fix section. "Deviations" links its dated or standing deviation list. A tool whose pass changed nothing visible says so.

| Tool | This pass | Deviations | Visible changes in this pass |
|---|---|---|---|
| ADExplorer | [Review fix pass](analysis/ADExplorer.md#review-fix-pass-2026-11-22) | [Deviations](analysis/ADExplorer.md#deviations) | settings in the original's registry key, signed and sealed binds |
| AdInsight | [Review fix pass](analysis/AdInsight.md#review-fix-pass-2026-11-22) | [Deviations](analysis/AdInsight.md#deviations) | hook DLL from the same build, squatted pipe refused |
| AdRestore | [Review fix pass](analysis/AdRestore.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/AdRestore.md#deliberate-deviations) | `Restore failed: <code>` on any nonzero result, C0 controls as `.` |
| Autologon | [Review fix pass](analysis/Autologon.md#review-fix-pass-2026-11-22) | [Deliberate deviation (2026-11-22)](analysis/Autologon.md#deliberate-deviation-2026-11-22) | plaintext fallback refused (exit 4), LSA secret deleted on disable, cleanup warnings |
| Autoruns | [Review fix pass](analysis/Autoruns.md#review-fix-pass-g1-2026-11-22) | [Deviations](analysis/Autoruns.md#deviations) | scan on a worker with a status line, publisher from the verified signature, the original's Hide Microsoft filter |
| Coreinfo | [Review fix pass](analysis/Coreinfo.md#review-fix-pass-2026-11-22) | [Deviations](analysis/Coreinfo.md#deviations) | registry strings read terminated |
| CredentialsFileView | [Review fix pass](analysis/CredentialsFileView.md#review-fix-pass-2026-11-22) | [Deviations](analysis/CredentialsFileView.md#deviations) | no DPAPI prompts, files over 1 MiB skipped, scan errors in the status bar, well-formed XML |
| DebugView | [Review fix pass](analysis/DebugView.md#review-fix-pass-2026-11-22) | [Deliberate deviation (2026-11-22)](analysis/DebugView.md#deliberate-deviation-2026-11-22) | failed Save reported, status note past 1 GB of history |
| FileTypesMan | [Review fix pass](analysis/FileTypesMan.md#review-fix-pass-2026-11-22) | [Deviations](analysis/FileTypesMan.md#deviations) | failed association changes reported |
| HeapMemView | [Review fix pass](analysis/HeapMemView.md#review-fix-pass-2026-11-22) | [Deviations](analysis/HeapMemView.md#deviations) | failed opens reported, unreadable blocks skipped on export |
| iconsext | [Review fix pass](analysis/iconsext.md#review-fix-pass-2026-11-22) | [Deviations from the original](analysis/iconsext.md#deviations-from-the-original-all-noted-deliberately) | illegal name characters saved as `_`, a broken group counts as failed and leaves no file, window title not cut at 1,024 characters |
| LiveKd | [Review fix pass](analysis/LiveKd.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/LiveKd.md#deliberate-deviations) | symbol folder `C:\ProgramData\Symbols` over https, dump links refused |
| LoadOrder | [Review fix pass](analysis/LoadOrder.md#review-fix-pass-2026-11-22) | [Deviation](analysis/LoadOrder.md#deviation) | unrepresentable arguments refused |
| MIMEView | [Review fix pass](analysis/MIMEView.md#review-fix-pass-2026-11-22) | [Deviations](analysis/MIMEView.md#deviations) | toolbar colour, failed saves reported, scan errors shown, type-name length recorded |
| NTFSInfo | [Review fix pass](analysis/NTFSInfo.md#review-fix-pass-2026-11-22) | [Deviations from the original](analysis/NTFSInfo.md#deviations-from-the-original) | unrepresentable arguments refused |
| OfficeIns | [Fix pass](analysis/OfficeIns.md#fix-pass-2026-11-22) | [Deviations](analysis/OfficeIns.md#deviations) | HTML and XML layouts now the original's, ANSI escaping |
| OutlookAttachView | [Review fix pass](analysis/OutlookAttachView.md#review-fix-pass-2026-11-22) | [Deviations](analysis/OutlookAttachView.md#deviations-1) | ANSI escaping, XML C0 drop, view toggles no longer rescan |
| PreviousFilesRecovery | [Fix pass](analysis/PreviousFilesRecovery.md#fix-pass-2026-11-22) | in the pass section | copy-out skips reparse points |
| ProcDump | [Review fix pass](analysis/ProcDump.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/ProcDump.md#deliberate-deviations), [2026-12-20](analysis/ProcDump.md#deliberate-deviation) | `-md` rejected, protected dump DACL, dump links refused, zeros after the `-e` exception context (2026-12-20) |
| ProcessExplorer | [Review fix pass](analysis/ProcessExplorer.md#review-fix-pass-g1-2026-11-22) | [Deliberate deviations](analysis/ProcessExplorer.md#deliberate-deviations) | lower pane no longer refreshes every second, error boxes on failed actions, Find cancellable |
| ProductKeyScanner | [Review fix pass](analysis/ProductKeyScanner.md#review-fix-pass-2026-11-22) | [Deviations](analysis/ProductKeyScanner.md#deviations-all-deliberate-noted) | private clipboard, full JSON escaping, XML C0 drop, long text lines whole |
| PsExec | [Review fix pass](analysis/PsExec.md#review-fix-pass-2026-11-22) | [Deliberate deviations (2026-11-22)](analysis/PsExec.md#deliberate-deviations-2026-11-22) | `-u` with `-l` refused, limited token fails closed, partial list failure exits 1 |
| PsFile | [Review fix pass](analysis/PsFile.md#review-fix-pass-2026-11-22) | in the pass section | unrepresentable arguments refused |
| PsGetSid | [Review fix pass](analysis/PsGetSid.md#review-fix-pass-2026-11-22) | [Deliberate deviations (2026-11-22)](analysis/PsGetSid.md#deliberate-deviations-2026-11-22) | short helper replies fail, the real connect error printed |
| PsInfo | [Review fix pass](analysis/PsInfo.md#review-fix-pass-2026-11-22) | [Deviations](analysis/PsInfo.md#deviations) | a failed `-u` logon stops that computer |
| PsKill | [Review fix pass](analysis/PsKill.md#review-fix-pass-2026-11-22) | [Deliberate deviations (2026-11-22)](analysis/PsKill.md#deliberate-deviations-2026-11-22) | failed `-u` connect stops, short replies fail, reused PID not killed |
| PsList | [Review fix pass](analysis/PsList.md#review-fix-pass-2026-11-22) | [Deviations](analysis/PsList.md#deviations) | the original's exit codes, unrepresentable arguments refused |
| PsLoggedOn | [Review fix pass](analysis/PsLoggedOn.md#review-fix-pass-2026-11-22) | [Deviations](analysis/PsLoggedOn.md#deviations) | unrepresentable arguments refused |
| PsLogList | [Review fix pass](analysis/PsLogList.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/PsLogList.md#deliberate-deviations) | C0 controls as `.`, malformed records stop the dump, no clear after a failed read |
| PsPasswd | [Review fix pass](analysis/PsPasswd.md#review-fix-pass-2026-11-22) | [Deviations](analysis/PsPasswd.md#deviations) | sets only the password, stops on a failed `-u` connect |
| PsPing | [Review fix pass](analysis/PsPing.md#review-fix-pass-2026-11-22) | in the pass section | unrepresentable arguments refused |
| PsService | [Review fix pass](analysis/PsService.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/PsService.md#deliberate-deviations) | exit 1 on failed commands, restart timeout, unusual ACE types skipped |
| PsShutdown | [Review fix pass](analysis/PsShutdown.md#review-fix-pass-2026-11-22) | [Deliberate deviations (2026-11-22)](analysis/PsShutdown.md#deliberate-deviations-2026-11-22) | failed `-u` connect stops, short replies fail, multi-target exit fold |
| PsSuspend | [Review fix pass](analysis/PsSuspend.md#review-fix-pass-2026-11-22) | [Deliberate deviations (2026-11-22)](analysis/PsSuspend.md#deliberate-deviations-2026-11-22) | failed `-u` connect stops, short replies fail |
| RamMap | [Review fix pass](analysis/RamMap.md#review-fix-pass-g1-2026-11-22) | [Deviations](analysis/RamMap.md#deviations) | none recorded in the note |
| rdpv | [Review fix pass](analysis/rdpv.md#review-fix-pass-2026-11-22) | [Deviations from the original](analysis/rdpv.md#deviations-from-the-original) | oversized `.rdp` files skipped, XML C0 drop, private clipboard, long text lines whole |
| ShadowCopyView | [Fix pass](analysis/ShadowCopyView.md#fix-pass-2026-11-22) | in the pass section | copy-out skips reparse points, scan errors shown |
| SimpleProgramDebugger | [Review fix pass](analysis/SimpleProgramDebugger.md#review-fix-pass-2026-11-22) | [Deviations](analysis/SimpleProgramDebugger.md#deviations) | quoted command line, XML C0 drop, Unload Dll path from the load |
| SimpleWMIView | [Fix pass](analysis/SimpleWMIView.md#fix-pass-2026-11-22) | [Deviations (2026-11-22)](analysis/SimpleWMIView.md#deviations-2026-11-22) | numbers with their own sign and width, XML C0 drop, ANSI escaping, background query |
| smsniff | [Review fix pass](analysis/smsniff.md#review-fix-pass-2026-11-22) | [Deviations](analysis/smsniff.md#deviations) | lower pane limits now the original's, ANSI escaping, failed saves reported |
| SniffPass | [Review fix pass](analysis/SniffPass.md#review-fix-pass-2026-11-22) | [Deviations](analysis/SniffPass.md#deviations) | parser matches the original on edge input, temp reports deleted at exit, private clipboard, XML C0 drop |
| Strings | [Review fix pass](analysis/Strings.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/Strings.md#deliberate-deviations) | junctions not followed under `-s`, unrepresentable arguments refused |
| TaskSchedulerView | [Fix pass](analysis/TaskSchedulerView.md#fix-pass-2026-11-22) | [Deviations (2026-11-22)](analysis/TaskSchedulerView.md#deviations-2026-11-22) | exit 1 on failed actions, XML C0 drop, ANSI escaping |
| VMMap | [Review fix pass](analysis/VMMap.md#review-fix-pass-g1-2026-11-22) | none | no visible output changed |
| VNCPassView | [Review fix pass](analysis/VNCPassView.md#review-fix-pass-2026-11-22) | [Deviations](analysis/VNCPassView.md#deviations) | exports match the original, passwords read in the ANSI code page |
| Whois | [Review fix pass](analysis/Whois.md#review-fix-pass-2026-11-22) | [Deliberate deviations](analysis/Whois.md#deliberate-deviations) | referral, size and wait limits, C0 controls as `.` |
| WinObj | [Review fix pass](analysis/WinObj.md#review-fix-pass-2026-11-22) | [Deliberate deviation (2026-11-22)](analysis/WinObj.md#deliberate-deviation-2026-11-22) | the original's settings file and 2 second refresh, unreadable directories explained |
| WinUpdatesView | [Fix pass](analysis/WinUpdatesView.md#fix-pass-2026-11-22) | [Deviations](analysis/WinUpdatesView.md#deviations) | sort and vertical HTML now the original's |

Shared changes that reach several tools are recorded in each affected note: the PsTools target fold and `@file` handling (`PsTools.h`), the refusal of unrepresentable arguments in the ANSI-main tools, the XML C0 drop and the narrow-first ANSI escaping.

## 2026-11-18 and earlier

- `47e1349` (2026-11-18): the GUI window classes split into header and source (HRC).
- `b0513a3` (2026-11-18): the console tools refactored into units, Process Explorer and AdInsight added.
- `c62d7fb` (2026-11-18): the Sysinternals GUI tools recreated.
- `888668b` (2026-11-18): rebranded as 0xntpower recreations. The HTML report credit line no longer links to nirsoft.net, console banner lines two and three carry the recreation credit, and the registry root moved from `Software\NirSoft\<Tool>` to `Software\0xntpower\<Tool>`. Validation rows recorded before it that compare those bytes no longer hold. The 39 affected notes each have a "Recreation credit (2026-11-18)" section.
- `d9ad68d` (2026-11-18): 20 Sysinternals command-line tools recreated.
- `73b6d48` (2026-11-18): 18 NirSoft utilities recreated in C++20 and WTL. During this work most NirSoft tools moved their settings from the registry to `<Tool>.cfg` beside the exe, as their originals do (each note's "Fidelity and HRC pass" section).
- `76c5069` (2026-11-16): initial commit.
