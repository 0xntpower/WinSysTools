# Autoruns (Sysinternals) recreation

Source-accurate C++20 plus WTL recreation of a core subset of the Sysinternals
Autoruns autostart viewer, reverse-engineered from `targets/sysinternals/Autoruns64.exe`
(version 14.3, a recent build). The project lives at `src/Autoruns/`, built x64
Debug and Release with VS 2022 Community MSBuild, toolset v143.

Autoruns is large. The approach was to survey the binary, confirm the durable
facts (registry keys, value names, the service and driver filters, the EULA
flow, the manifest and the command identifiers), and then reproduce a focused
core subset well rather than every provider.

## Reverse-engineering findings

Engine: IDA idalib MCP over the existing `Autoruns64.exe.i64`.

- **Config key**: `HKCU\Software\Sysinternals\Autoruns` (string at `0x1400da1e8`).
  The EULA uses `Software\Sysinternals\%s` with the app name filled in.
- **EULA**: `sub_140062810` checks and writes a REG_DWORD named `EulaAccepted`
  under the per-app key, after a dialog or a console Y and N prompt on Nano and
  IoT. `-accepteula` and `/accepteula` skip the dialog and record consent. The
  recreation mirrors this in `Eula.h`.
- **Filter value names** (in `sub_14002F640`, `sub_140030F40` and others):
  `HideEmptyEntries`, `HideMicrosoftEntries`, `HideWindowsEntries` and
  `HideVirusTotalCleanEntries`. The recreation persists the three in-scope ones
  under the config key with those exact names.
- **Services and Drivers** (`sub_1400891E0`): the provider reads each
  `HKLM\System\CurrentControlSet\Services\<name>` subkey, keeps a service when
  `Type` carries a Win32 service bit and `Start` is auto or demand, and a driver
  when `Type` is a kernel or file-system driver. The image comes from
  `ServiceDll` (in the key or the `Parameters` subkey) for a shared host,
  otherwise from `ImagePath`. The enabled state follows `Start` not equal to 4
  (disabled). The recreation reproduces this in `Enumerators.cpp`.
- **Manifest**: the embedded manifest is `asInvoker`, with two
  `Microsoft.Windows.Common-Controls` version 6 dependencies, `dpiAware` true,
  `dpiAwareness` `PerMonitorV2, system`, `gdiScaling` true and four `supportedOS`
  ids. Autoruns elevates in-app through a Run as Administrator path rather than
  requiring admin up front. The recreation's `Autoruns.manifest` matches this
  byte-for-byte in structure (verified with `mt.exe` on both binaries).
- **Command identifiers**: the menu uses the standard MFC values (`ID_FILE_OPEN`
  57601, `ID_FILE_SAVE` 57603, `ID_EDIT_COPY` 57634, `ID_EDIT_FIND` 57636,
  `ID_EDIT_CLEAR` 57632 for Delete, `ID_VIEW_REFRESH` 59395, `ID_APP_ABOUT`
  57664, `ID_APP_EXIT` 57665) plus Autoruns items in the 0x8000 range
  (Jump to Entry 32804, Jump to Image 32805, Verify Image 32806, the three Hide
  filters 32811 to 32813, and the rest). The recreated menu reuses the extracted
  numeric ids.
- **Publisher format**: the binary shows `(Verified) <signer>` and
  `(Not Verified) <company>` (both with a capital V, confirmed by the live
  original showing `(Not Verified) TMOG`). The service-host special case string
  `(SvcHost not Verified)` is at `0x1400e8798`.

## Core subset reproduced

Tabs: an **Everything** aggregate plus **Logon**, **Services**, **Drivers**,
**Scheduled Tasks** and **Winlogon**. Columns: **Autorun Entry**, **Description**,
**Publisher**, **Image Path**, **Timestamp**, a stubbed **Virus Total** column and
the enabled checkbox. Entries group under bold location header rows, as in the
original.

- **Logon**: HKLM and HKCU `...\CurrentVersion\Run` and `RunOnce` (plus the HKLM
  Wow6432Node Run), and the common and per-user Startup folders. Startup-folder
  shortcuts resolve to their target through `IShellLink`.
- **Services**: `HKLM\System\CurrentControlSet\Services` filtered to Win32
  services with auto or demand start.
- **Drivers**: the same hive filtered to kernel and file-system drivers.
- **Scheduled Tasks**: the Task Scheduler 2.0 COM store, walked recursively,
  with the exec action path as the image.
- **Winlogon**: `Userinit`, `Shell`, `Taskman`, `VmApplet`, `GinaDLL`, `System`
  and `AppSetup`.

Description and company come from the image version info (`GetFileVersionInfo`).
Signature verification runs `WinVerifyTrust` with
`WINTRUST_ACTION_GENERIC_VERIFY_V2` on a background thread. It verifies the
embedded signature first, then falls back to catalog verification for the many
Windows components that carry no embedded signature. The catalog path hashes the
file with SHA-256 (`CryptCATAdminAcquireContext2` plus
`CryptCATAdminCalcHashFromFileHandle2`), finds the catalog through
`CryptCATAdminEnumCatalogFromHash`, and verifies through `WTD_CHOICE_CATALOG`
with `WINTRUST_CATALOG_INFO.hCatAdmin` set so the member is hashed with the same
algorithm. The signer name comes from the catalog certificate, which reports
`Microsoft Windows` for OS files. Without the `hCatAdmin` field the verify
returns `TRUST_E_NOSIGNATURE` and every Windows image reads as unverified, which
was the one real bug found and fixed during validation.

The filters **Hide Windows entries**, **Hide Microsoft entries** and **Hide
empty locations** key off the signature result. A Microsoft entry is one
verified to a Microsoft signer, a Windows entry is a Microsoft one whose image
lives under the Windows directory, so nothing is hidden until verification
completes. Hide empty locations drops a location header with no visible entries.

Toolbar, menu, listview, Jump to Entry (regedit at the key through the
`LastKey` preference, or Explorer for a folder location), Jump to Image
(`explorer /select,<path>`), Verify Image, Properties, Copy and Find are all
present. The toolbar carries the light fix from the guide (`PinToolbarLight`
after it is built, the `WM_ERASEBKGND` handler returning `FillFrameBtnFace`).

`-accepteula` is honoured and acceptance is recorded as described above. The
About dialog shows the required credit and `Author: 0xntpower`.

## Read-only and safety

This recreation only enumerates and displays. It never deletes, disables,
unchecks or edits a real autorun entry. The Delete menu item is wired to an
explicit read-only notice. The one registry write outside its own config is
regedit's `LastKey` preference for Jump to Entry, which touches no autorun entry.

## Out of scope

Reproduced as a tab or a menu item for fidelity, with an empty or stubbed body
and a notice where a command is invoked:

- VirusTotal integration and its column (the column is shown, always empty).
- The other provider tabs, all shown empty: Explorer, Internet Explorer, Codecs,
  Boot Execute, Image Hijacks, AppInit, KnownDLLs, Winsock Providers, Print
  Monitors, LSA Providers, Network Providers, WMI, Office.
- Compare, Save and Open of the `.arn` scan file.
- Analyze Offline System.
- Search Online and Process Explorer launch.
- Scan Options dialog, Font, theme switching and Always On Top beyond the menu
  state.

Userinit and Shell are placed under the Winlogon category, matching where the
real Autoruns shows them, rather than duplicated under Logon.

## Validation

Both the original `Autoruns64.exe` and the rebuild were launched read-only on
the same machine and compared. Evidence captured during the session:

- **Manifest**: `mt.exe` on both binaries shows an identical structure,
  `asInvoker` with the two Common-Controls version 6 dependencies, the same dpi
  settings and the same four `supportedOS` ids.
- **Title and geometry**: the rebuild opens at
  `Autoruns - Sysinternals: www.sysinternals.com`, a wide default window with
  saved placement restored from the config.
- **Toolbar**: the `ToolbarWindow32` empty band reads 240,240,240 on a dark-mode
  system, so the light fix holds.
- **Entries**: the core locations match. Logon shows the same Run-key entries
  with matching image paths and publishers (SecurityHealth to
  `SecurityHealthSystray.exe` verified Microsoft Windows, third-party apps
  verified to Discord, Valve, Broadcom, Oracle, Blizzard, Google, Docker,
  Tailscale and others). Services found 68 Win32 services with auto or demand
  start, Drivers found 52 kernel and file-system drivers with the disabled ones
  shown unchecked, Scheduled Tasks found 156 tasks with their exec image paths,
  and Winlogon resolved Userinit, Shell and VmApplet to verified Microsoft
  Windows images.
- **Publisher and signature**: verified images show `(Verified) <signer>` and
  unverified images show `(Not Verified) <company>`, matching the original's
  formatting, including catalog-signed Windows files reported as
  `(Verified) Microsoft Windows`.
- **About**: the credit line renders as required.

## Build

- `MSBuild src\Autoruns\Autoruns.vcxproj /p:Configuration=Debug /p:Platform=x64`
- `MSBuild src\Autoruns\Autoruns.vcxproj /p:Configuration=Release /p:Platform=x64`

Both configurations build clean. The only warning is the shared `/Ob3` override
from `Directory.Build.targets`, common to the other tools.

## Header and unit split (MainFrame.cpp)

The `CMainFrame` method bodies were moved out of `MainFrame.h` into a new
`MainFrame.cpp`, behaviour preserving. The header fell from 898 lines to 209
(class shape only -- members, the WTL macros, the message map and the method
declarations), and `MainFrame.cpp` holds the 876 lines of moved bodies.
`MainFrame.cpp` was added to the `ClCompile` group in `Autoruns.vcxproj` next to
`Autoruns.cpp` and `Enumerators.cpp`. All Autoruns sources were re-run through
clang-format (the HRC Allman config), and both Debug and Release x64 rebuilt
clean with only the shared `/Ob2` to `/Ob3` override note.

Re-validated after the split, strictly read-only (no entry was disabled, deleted
or changed, and nothing was shut down):

- **Opens and populates.** The frame opens at
  `Autoruns - Sysinternals: www.sysinternals.com`, 1000 by 620, with the saved
  placement and filter state restored from the config key. The Everything tab
  fills, and each category tab fills with its own set: Logon, Services (68
  services plus a header row), Drivers (52 plus a header), Scheduled Tasks (156
  plus a header) and Winlogon (Userinit, Shell and VmApplet, shown once Hide
  Windows is turned off). With the saved Hide Windows and Hide Empty filters on,
  the Microsoft Windows locations fold away exactly as before, which is why
  Winlogon reads empty until those filters are cleared.
- **Publisher resolves.** The background Authenticode verify still runs on its
  own thread and posts back, so the Publisher column fills with
  `(Verified) <signer>` and `(Not Verified) <company>` after the scan (voidtools,
  Discord, Valve, Oracle, Blizzard, Razer, Canva and the Microsoft catalog
  signers all seen). This confirms the `WM_APP_VERIFY_DONE` handler and the
  follow-up list rebuild survived the move.
- **Toolbar stays light.** The `ToolbarWindow32` child (found with
  `FindWindowExW(frame, 0, "ToolbarWindow32", null)`) has a 984 by 26 client
  area, and its empty band samples **240,240,240**, the button-face value, so
  the `PinToolbarLight` plus `OnEraseBkgnd` fix came through the move intact.
- **Geometry matches.** The frame opens at the same 1000 by 620 default and
  restores saved placement, the same as before the split.

### WTL notes for the scaling pass

- The message map (`BEGIN_MSG_MAP` through `END_MSG_MAP`) and
  `DECLARE_FRAME_WND_CLASS` stay in the header. The map expands into
  `ProcessWindowMessage` inside the class and needs only the method
  declarations, so the handlers move out freely.
- `CMainFrame` is a plain class, so its members get ordinary `CMainFrame::Method`
  definitions in the `.cpp` with no template boilerplate for the
  `CFrameWindowImpl<CMainFrame>` base.
- Drop the `override` keyword on the out-of-line definition.
  `PreTranslateMessage` keeps `override` on its declaration only. The
  `[[nodiscard]]` on the three filter predicates stays on the declaration, and
  the `const` qualifier stays on both the declaration and the definition.
- Keep the WTL handler parameter lists exact, including the trailing `BOOL&`
  reference, or the map macros fail to bind the handler.
- Every method moved out. There were no trivial one-line accessors worth keeping
  inline, so the header is declarations only.

## Review fix pass (G1, 2026-11-22)

Rows from `.full-review\fix-index.md` handled in this pass: Q-M18, Q-M17, 2B.A-M1, 2B.A-M2, 2B.A-L1, S-L32, S-L33, S-M4, A-M1, A-M3, A-M5, A-H1, B-M1, B-M3, B-L2, B-L5, B-L8, B-L12, 1A-L4, D-M13 and the `RewsPermissive` opt-out (F0a-7).

### What changed

- **Scan on a worker (Q-M18, Q-M17, B-L8).** `ar::EnumerateAll` runs on a `std::jthread` with its own COM apartment. Each provider reports itself as it starts, and the status bar reads `Scanning Logon...`, `Scanning Services...` and so on, the original's own strings. Esc cancels a running scan (the original's `Press ESC to Cancel`) and the status reads `Cancelling...`. The result comes back through the shared `PostOwned` and `TakePosted`, so a result for a closed window or an older scan is freed, not leaked. The verify worker is a `std::jthread` too, stopped and joined before a new scan and in `OnDestroy`, which then drains both messages.
- **Costs (2B.A-M1, 2B.A-M2, 2B.A-L1).** Icon indexes are cached by image path for the life of a scan. One `ar::sig::Verifier` per verify pass holds one SHA-256 catalog admin context. Services and Drivers come from one pass over the Services hive and keep their order, services first.
- **Signatures (S-L32).** The signer name is read from the state of the verify itself through `WTHelperProvDataFromStateData` and `WTHelperGetProvSignerFromChain`, the two calls the original imports, instead of re-opening the file or catalog afterwards. Revocation is checked across the chain from the local cache only. A certificate the cache shows as revoked fails, a status that is not in the cache does not.
- **Hide Microsoft and Hide Windows (S-L32).** Taken from the original's filter at `Autoruns64.exe` `0x1400588D0` (decompiled with rea, IDA had no free worker): with signature verification on, an entry is a Microsoft entry when it is verified and its publisher name, upper-cased, contains `MICROSOFT`, and a Windows entry when it also contains `WINDOWS`. An image whose path contains one of the original's twelve script hosts and loaders (`\CMD.EXE`, `\REGSVR32.EXE`, `\RUNDLL.EXE`, `\RUNDLL32.EXE`, `\CSCRIPT.EXE`, `\WSCRIPT.EXE`, `\POWERSHELL.EXE`, `\PWSH.EXE`, `\MSHTA.EXE`, `\PCALUA.EXE`, `\SCRIPTRUNNER.EXE`, `\INFDEFAULTINSTALL.EXE`, the table at `0x14010D440` read by `0x14007F730`) is never hidden. The rebuild always verifies, so this is the rule that applies. The Windows-folder prefix test the rebuild used is the original's rule with verification off only.
- **Image resolution (S-L33).** A bare image name is looked up in System32, the Windows folder and the App Paths registration (per user first), never through `SearchPathW(nullptr)`, which searched this tool's folder and the current folder first. A relative path is no longer tested against the current folder.
- **Launches (S-M4).** Jump to Entry starts `<Windows folder>\regedit.exe` and Jump to Image `<Windows folder>\explorer.exe`, as the original's `%systemroot%\regedit.exe` and `%systemroot%\explorer.exe` strings do.
- **Shared units.** `Settings.h` reads and writes the same values through the shared `RegKey`, every write checked (A-M1). The regedit `LastKey` write goes through it too. The gate is `common\Eula.h` with the descriptor in `Autoruns.cpp` (A-M3). The keys are the original's: `0x140062ED0` checks HKLM `Software\Sysinternals`, HKCU `Software\Sysinternals`, then HKCU `Software\Sysinternals\Autoruns`, the order this tool already used. `ScanResult` carries the first provider that failed to the status bar (A-M5). The frame derives from `rews::LightToolbarFrame` (A-H1), Copy uses `rews::CopyTextToClipboard` (1A-L4), the status counts and version strings use `rews::FormatW` (B-M3), COM is a `rews::ComInit` (B-L2), the Startup folders come from `SHGetKnownFolderPath` (B-L5), and a Find dialog that fails to create is freed (B-L12).
- **Conformance (B-M1).** The `CComQIPtr` in the task walker takes `action.p`, so the project builds under `/permissive-` and the `RewsPermissive` line is gone.

## Deviations

- Publisher text. For 28 of the 875 images on the review machine the Publisher column changed, because the signer now comes from the verified signature: 26 third-party drivers that carry an embedded vendor signature and a WHQL catalog signature now read `(Verified) Microsoft Windows Hardware Compatibility Publisher`, Discord's helper reads `Discord Inc.` in place of a certificate's common name, and Teams reads `Microsoft Corporation`. This follows the original's imports rather than a capture of the original's column, which was not taken.
- Hide Microsoft and Hide Windows now follow the original's verified-mode rule above. Compared with the rebuild before this pass: script hosts stay visible, a Microsoft Corporation image under the Windows folder is no longer a Windows entry, and a Microsoft Windows signed image outside it now is. WHQL-signed third-party drivers count as Windows entries, as in the original.
- A certificate that the local revocation cache lists as revoked fails verification. Not checked against the original.
- Bare image names no longer resolve through the current folder, this tool's folder or PATH (S-L33).
- The list stays on the previous scan until the new one is handed back, and the status shows the scanning step. Before, the window blocked until the scan ended. If a provider fails, its reason follows the status text.

### Validation

- Before and after: a console harness built against the snapshot sources and the new ones dumped every location, entry, image path and timestamp from `EnumerateAll`, then the verify verdict, signer, company, Publisher text and both filter flags for each of the 875 distinct images. Every location and entry line is identical. The signature lines differ only as listed under Deviations.
- `tests\AutorunsTests` (Debug, Release, Asan and Analyze x64), with HKCU redirected to a throwaway key: image resolution including files planted in the current folder and beside the exe and a synthetic App Paths entry, the filter rule including the script hosts, a catalog-signed system file, a byte-identical copy, a tampered copy and an unsigned exe through `WinVerifyTrust`, the settings round trip and a write-protected key, synthetic Run values found and resolved, the category order, Services and Drivers from one pass, a pre-stopped scan, and the real frame scanning on its worker, filling the list, cancelling with Esc and shutting both workers down.
- Build: Debug and Release x64 rebuilt with `/t:Rebuild` and no opt-out, 0 warnings. `check-hardening.ps1` clean. `tests\gui\ui-loop.ps1 -Case autoruns`: 1000 by 620, toolbar 240,240,240, the same as the baseline.
