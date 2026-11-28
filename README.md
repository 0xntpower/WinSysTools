# WinSysTools

![ci](https://github.com/0xntpower/WinSysTools/actions/workflows/ci.yml/badge.svg?branch=main)

Independent, source-accurate recreations of NirSoft and Sysinternals Windows utilities by **0xntpower**. Each tool is reverse-engineered from its original binary (IDA Pro as the primary decompiler, rea with its Ghidra backend as the cross-check) and rewritten from scratch in **C++20**: the GUI tools with **WTL 10** and ATL, the command-line tools as plain console programs. The aim is faithful behaviour, not a transliteration of decompiled output. The GUI tools reuse the originals' menu, dialog and icon resources so the windows look the same.

Two Visual Studio solutions, one project per tool under `src/`:
- **`rews.sln`**: the 18 NirSoft GUI tools.
- **`sysinternals.sln`**: the 9 Sysinternals GUI tools and the 21 Sysinternals command-line tools.

How the tree fits together (families, shared code, build policy, tests, elevation) is in [`ARCHITECTURE.md`](ARCHITECTURE.md). What changed and when is in [`CHANGELOG.md`](CHANGELOG.md).

## Status

- **18 NirSoft GUI tools**: complete. See each note for what its validation covered.
- **9 Sysinternals GUI tools** (Process Explorer, Autoruns, VMMap, RAMMap, DebugView, WinObj, AD Explorer, AdInsight, Autologon): the core of each tool. Each note lists what is out of scope.
- **21 Sysinternals command-line tools** (Strings, Coreinfo, NTFSInfo, Whois, LoadOrder, AdRestore, ProcDump, LiveKd and the 13 PsTools): complete. See each note for what its validation covered.

Per-tool reverse-engineering notes and validation evidence live in `analysis/<Tool>.md`. Some data sources could not be exercised on the review machine, and those notes say so: the OutlookAttachView MAPI walk, the ShadowCopyView and PreviousFilesRecovery copy-out on real snapshots, AdRestore and ADExplorer against a domain, and a populated SniffPass or smsniff comparison with the original, which has no headless export.

## Prerequisites

- **Visual Studio 2022 17.14** with the C++ desktop workload, the v143 toolset (MSVC 14.44), the ATL component and the Spectre-mitigated runtime and ATL libraries (Release links them). Windows SDK 10.0.26100.0, which `Directory.Build.props` pins.
- **ATL.** VS 2022's MSVC 14.44 (v143) has it. A VS 2026 install has ATL only for its own toolset (v145, MSVC 14.51), not for its side-by-side copy of 14.44. Build with the VS 2022 MSBuild so every project stays on v143. A wrong MSBuild stops early with "ATL is missing for toolset ...".
- **WTL 10.0.10320** is vendored in `third_party/wtl/include` (MS-PL, licence beside it), so nothing needs to be installed. Pass `/p:WtlIncludeDir=...` to use another copy.
- **PowerShell 7** for the scripts under `tests/`, and the C++ AddressSanitizer component, since every test project has an `Asan` configuration.
- Optional: the C++ Clang tools (`tests/run-tidy.ps1`, `clang-format`).

## Build

`.\build.ps1` builds every Release binary the way Visual Studio's Build Solution does (`-Rebuild` cleans first). It runs these four builds, which also work by hand:

```powershell
$msbuild = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -version '[17.14,18.0)' `
    -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATL `
    -find 'MSBuild\Current\Bin\MSBuild.exe' | Select-Object -First 1
& $msbuild rews.sln /m /p:Configuration=Release /p:Platform=x64
& $msbuild rews.sln /m /p:Configuration=Release /p:Platform=Win32
& $msbuild sysinternals.sln /m /p:Configuration=Release /p:Platform=x64
& $msbuild sysinternals.sln /m /p:Configuration=Release /p:Platform=Win32
```

Each project builds only the platforms its original shipped: 26 are x64 only, 3 are Win32 only (iconsext, rdpv, VNCPassView) and 19 build both. A solution maps every project to the platforms it has, so both passes are needed. `tests\build-matrix.ps1` rebuilds every configuration of every project, fails on any warning, and checks the exploit mitigations of every binary.

Outputs: a solution build writes to `x64\<Configuration>\` and `<Configuration>\` (Win32) at the repo root, a project build to `src\<Tool>\x64\<Configuration>\` and `src\<Tool>\<Configuration>\`.

Every configuration, Debug included, builds at `/W4 /WX /permissive- /sdl` and links with ASLR, DEP, CET shadow stack and System32-only dependent loading. Release adds Control Flow Guard, Spectre mitigation, high-entropy ASLR and EH continuation metadata on x64, LTCG and reproducible output. Both configurations link the static CRT, so no binary needs the CRT DLLs. The details are in `ARCHITECTURE.md` and `Directory.Build.targets`.

## Tests and validation

```powershell
& .\tests\run-tests.ps1      # every test project, the shipped /selftest checks, the integration scripts
& .\tests\regress.ps1        # original against rebuild, needs REWS_TARGETS (prints SKIP otherwise)
```

A tool counts as validated when its output on populated synthetic input matches the original's byte for byte (the `/s*` export for a GUI tool, stdout, stderr and the exit code for a console tool), its window geometry matches with the config cleared, and every decoder passes a known-answer vector from outside the code. A match on empty output proves the framing only. The full rule is step 7 of `analysis/RECONSTRUCTION-GUIDE.md`, and `tests/README.md` describes every lane.

Decoders checked against an outside answer in `tests/<Tool>Tests`: VNCPassView (DES against Windows CNG and the published "Secure!" vector), rdpv and CredentialsFileView (DPAPI blobs sealed by Windows itself), ProductKeyScanner (an independent base-24 encoder), SniffPass (Base64 against `CryptStringToBinaryA`). The rdpv DPAPI round trip and the VNCPassView exports have also been compared with the original binaries.

The originals are not in this repository. `tests\regress.ps1` and the GUI loop find them through the `REWS_TARGETS` environment variable.

## Scope and safety

- **Elevation.** Autologon, FileTypesMan, PreviousFilesRecovery, RAMMap, ShadowCopyView, SniffPass and smsniff carry a `requireAdministrator` manifest. LiveKd checks for elevation at run time. The rest run as invoker. The full table is in `ARCHITECTURE.md`.
- **Secrets.** CredentialsFileView, OutlookAttachView, ProductKeyScanner, rdpv, SniffPass, smsniff and VNCPassView surface credentials, keys, passwords or mail. Run them only on synthetic data when testing, and never paste their output anywhere.
- **No live capture.** The SniffPass and smsniff recreations are the viewer and the parser only. They never open an adapter or read a packet. smsniff reads saved `.ssp` files, SniffPass parses only its self-test vectors.
- **`-accepteula`** in a Sysinternals recreation writes `EulaAccepted` under the real `HKCU\Software\Sysinternals\<Tool>` key, which also accepts the licence for the genuine tool.
- **Added switches.** `/selftest` in VNCPassView, rdpv, CredentialsFileView, ProductKeyScanner, SniffPass and smsniff, headless `/s*` exports in SniffPass, ProductKeyScanner and rdpv, and `-inject <pid>` in AdInsight are recreation additions for validation.
- **Recreation credit.** Every tool carries a recreation credit. The GUI tools show it in the About dialog. The HTML reports end with a credit line that names the tool and, in some tools, links to this repository instead of nirsoft.net. The command-line tools print it as banner lines two and three in place of the copyright and company lines. Settings and the key that `/deleteregkey` removes live under `HKCU\Software\0xntpower\<Tool>` where the original uses `HKCU\Software\NirSoft\<Tool>`. These are the intended differences in exported bytes and stored settings. Validation diffs run with `-nobanner` and leave out the HTML credit line.
- **Appearance.** Each GUI tool pins its menus and list headers to light mode and de-themes the toolbar, so the window matches the original on a dark-mode system.

## Runtime-loaded dependencies

There are no package manifests. These are the DLLs and programs the tools load by name at run time. Static imports resolve from System32 only in every binary (`/DEPENDENTLOADFLAG:0x800`). The six tools that load a DLL by bare name and are run elevated or with admin rights (OutlookAttachView, PreviousFilesRecovery, PsShutdown, ShadowCopyView, SniffPass, smsniff) call `HardenDllSearch()` (`src/common/DllSearch.h`) first, so a bare-name load searches System32 and the folders added with `AddSystemDllDirectory` only, never the exe folder, the current directory or PATH.

| Tool | Loads | From | When it is missing |
|---|---|---|---|
| smsniff | `wpcap.dll`, `Packet.dll` (Npcap or WinPcap) | `System32\Npcap\wpcap.dll` by full path, else `wpcap.dll` from System32 | Start Capture reports the backend state. Capture is disabled by design either way |
| SniffPass | `wpcap.dll`, `npptools.dll`, `NmApi.dll` (Network Monitor 3) | System32. `NmApi.dll` also by full path from `%ProgramFiles%\Microsoft Network Monitor 3\`, since the hardened search no longer finds it through PATH | The selected backend is reported missing with the original's text |
| OutlookAttachView | `mapi32.dll` and the Outlook MAPI provider | System32 (the MAPI stub) | "Extended MAPI (mapi32.dll) is not available on this system. Microsoft Outlook must be installed." |
| LiveKd | `kd.exe` or `windbg.exe` from the Debugging Tools for Windows | its own folder, `%ProgramFiles%\Debugging Tools for Windows (x64)`, absolute PATH entries, `%ProgramFiles%\Debugging Tools for Windows 64-bit`, `WindowsDebuggersRoot\x64`. Never the current directory or `C:\debuggers` | `Error finding kd.exe:` and a hint to pass `-k`, exit -1 |
| ShadowCopyView, PreviousFilesRecovery | `VssApi.dll` | System32 | ships with Windows |
| ProcDump, LiveKd | `dbghelp.dll` | System32 (`LOAD_LIBRARY_SEARCH_SYSTEM32`) | ships with Windows |
| PsShutdown | `Powrprof.dll` | System32 | ships with Windows |
| the PsTools | `netmsg.dll`, for network error text | System32 (`LOAD_LIBRARY_SEARCH_SYSTEM32`) | ships with Windows |
| AdInsight hook DLL | `wldap32.dll`, inside the traced process | a KnownDLL, so always the System32 copy | ships with Windows |

Dependency review and Dependabot alerts have nothing to read here. Dependabot watches only the pinned GitHub Actions.

## Licence and notes

This repository is public. No licence has been chosen yet, so the default copyright rules apply until the author picks one. `src/*/res/` holds resources extracted from the original binaries (menus, dialogs, string tables, icons, bitmaps and cursors) under their authors' terms, kept so the windows look the same. `third_party/wtl` is WTL 10.0.10320 under the MS-PL. The original NirSoft and Sysinternals binaries are not included and must never be committed.
