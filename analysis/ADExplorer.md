# Active Directory Explorer

Source-accurate recreation of Sysinternals **Active Directory Explorer** (ADExplorer),
focused on the browse and read path. Reconstructed from
`targets/sysinternals/ADExplorer64.exe` (x64, version 1.52, Mark Russinovich).
Project at `src/ADExplorer/`.

## What it is

ADExplorer connects to an Active Directory or LDAP server and browses it. A connect
dialog takes a server or domain name and an optional user and password. The main window
has a tree on the left of the directory hierarchy, rooted at the naming contexts from the
rootDSE, and an attribute list on the right for the selected object with the columns
Attribute, Syntax, Count and Value. A search dialog runs an LDAP filter. The full tool
also edits attributes, saves and compares snapshots, and creates and deletes objects,
all of which are out of scope here (see below).

## Key reverse-engineering findings

### Browse and read use ADSI, not raw ldap_search

The most important finding corrects the brief. The brief assumed the browse and read path
runs on `wldap32` (`ldap_search_ext_s` and `ldap_get_values`). The binary does not import
`ldap_search` at all. Its WLDAP32 imports are only `ldap_initW`, `ldap_connect`,
`ldap_set_optionW`, `ldap_bind_sW`, `ldap_modify_ext_sW`, `ldap_rename_ext_sW`,
`ldap_err2stringW` and `ldap_unbind`. Browse and read go through **ADSI** instead
(`ACTIVEDS`: `ADsOpenObject`, `IDirectorySearch`, `ADsBuildVarArrayStr`, `FreeADsMem`,
`ADsGetLastError`). WLDAP32 is reserved for the write path (modify and rename). This
matches the repo's own `AdRestore` recreation, which also binds through ADSI and writes
through `ldap_modify_ext_sW`. The two routes reach the same LDAP protocol operations, a
BASE read of the rootDSE, a ONELEVEL enumerate of a container, and a BASE read of an
object's attributes, so the recreation reproduces that exact call sequence through ADSI.

`ADsOpenObject` is called at many sites. The small wrapper `sub_1400067A0` binds a
container with flags `0x21` (`ADS_SECURE_AUTHENTICATION | ADS_FAST_BIND`) passing the
stored user and password. `sub_1400104D0` composes an `LDAP://<server>/schema/...` path
and binds the schema with flag `0x1` (`ADS_SECURE_AUTHENTICATION`).

### EULA and settings keys

From `sub_140001F90` (the EULA check):

- Acceptance is read, in order, from `HKLM\Software\Sysinternals`,
  `HKCU\Software\Sysinternals` and `HKCU\Software\Sysinternals\Active Directory Explorer`,
  value `EulaAccepted` (REG_DWORD), opened with `KEY_QUERY_VALUE | KEY_WOW64_64KEY`.
- The per-tool subkey is **`Active Directory Explorer`**, not `AD Explorer` as the brief
  guessed. The recreation records consent under
  `HKCU\Software\Sysinternals\Active Directory Explorer\EulaAccepted`.

Window placement and settings live under `HKCU\Software\MSDART\Active Directory Explorer`
(created in `WinMain` at `0x140022540`). The main dialog proc writes `ExplorerPos`
(REG_BINARY, the 44-byte WINDOWPLACEMENT) and `ExplorerSplit` (REG_DWORD, the splitter
position) there and reads both back without a type check. Since 2026-11-22 the recreation
uses the same key and values (`Settings.h`). It used an `ADExplorer.ini` beside the exe
before, which failed silently under a read-only folder (A-M2).

### Window and command structure (WinMain 0x140022540)

- Command line usage string, read from the binary:
  `adexplorer [-snapshot <connection-string> <snapshot-file>] [-noconnectprompt]`.
  The recreation honours `-noconnectprompt` and `-accepteula`, and accepts `-snapshot`
  while reporting that snapshots are out of scope.
- The main window is a modeless `MAIN` dialog created with `CreateDialogParamW`, template
  `MAIN` (`237 x 173` dialog units, `DS_CENTER`, resizable), dialog proc `sub_14001B780`.
  Its window class is `Active Directory Explorer Main`, menu `MENU_MAIN`.
- A second window class `WinSplitterClass` (`sub_14001A810`) is the tree and list splitter.
- The toolbar and status bar are created in the dialog proc, not in WinMain.

### Toolbar (CreateToolbarEx at 0x14001dbd7)

The toolbar uses bitmap resource `400` (a `192 x 15`, 4-bit strip of 12 images at 16 px) and
the `TBBUTTON` array at `0x140084B20`. Decoded buttons and commands:

| Image | Command id | Action |
|------:|-----------:|--------|
| 6 | 40072 | Connect |
| 3 | 117   | Search Container |
| 5 | 40058 | Compare Snapshot |
| 4 | 40073 | Create Snapshot |
| 1 | 40057 | Properties |
| 9 | 40077 | Back |
| 10 | 40076 | Forward |
| 11 | 40078 | History |

Back, Forward and History start disabled. The recreation reproduces this layout and the
light-mode toolbar fix from the guide.

### Source map (ADExplorer64.exe)

| Address | Role |
|---------|------|
| `0x140022540` | `WinMain`, MSDART settings key, arg parse, register classes, run the MAIN dialog |
| `0x14001B780` | main dialog proc, builds toolbar and status bar, hosts the tree and list |
| `0x14001A810` | `WinSplitterClass` window proc |
| `0x140001F90` | EULA check against the three registry locations |
| `0x140001820` | EULA write |
| `0x1400067A0` | `ADsOpenObject` container bind wrapper, flags `0x21` |
| `0x1400104D0` | schema bind, composes `LDAP://<server>/schema/` |
| `0x1400367E0` | write path, binds with `ldap_bind_sW` and calls `ldap_modify_ext_sW` |

## Core reproduced (the deliverable)

- **Connect dialog and connect logic.** `CConnectDlg` takes a server or domain, an optional
  user and password. `ad::Client::Connect` binds `LDAP://[server/]RootDSE` through
  `ADsOpenObject` and reads `defaultNamingContext`, `configurationNamingContext`,
  `schemaNamingContext` and the `namingContexts` list, matching a BASE read of the rootDSE.
- **Tree browse.** Expanding a node runs `ad::Client::EnumerateChildren`, an
  `IDirectorySearch` with scope `ADS_SCOPE_ONELEVEL` and filter `(objectClass=*)`, adding
  each child as a tree item labelled with its RDN. Expansion is lazy because a directory is
  large.
- **Attribute list.** Selecting an object runs `ad::Client::ReadAttributes`, an
  `IDirectorySearch` with scope `ADS_SCOPE_BASE` and all attributes, filling the columns
  Attribute, Syntax, Count and Value. The common syntaxes are formatted for display: DN
  string, unicode and other strings, integer and large integer, boolean as TRUE or FALSE,
  UTC time as local date and time, octet string as hex, `objectSid` as `S-1-...` through
  `ConvertSidToStringSidW`, and `objectGUID` as a GUID through `StringFromGUID2`.
- **Search dialog.** `CSearchDlg` takes a base DN, a raw LDAP filter and a scope (Subtree,
  One Level or Base), runs `ad::Client::Search`, and lists matching distinguished names.
  Double-clicking a result loads that object's attributes.

## Out of scope (reproduced for fidelity, body stubbed)

The menu, toolbar and some dialog resources for these are present for fidelity, but the
logic is not implemented. Each shows a short note when invoked.

- Snapshot save, snapshot compare and the snapshot file format (`File, Create Snapshot`,
  `Compare`, the `-snapshot` switch).
- Create and delete of objects.
- The modify history (Back, Forward, History).
- Favorites.
- Attribute **modify**. The original's write path is `sub_1400367E0` (`ldap_initW`,
  `ldap_set_optionW`, `ldap_connect`, `ldap_bind_sW`, then `ldap_modify_ext_sW`). An
  unreachable copy of it, never wired to the GUI, was removed on 2026-11-22 (S-M14), so
  the recreation has no write path and no WLDAP32 import.
- Rename (`ldap_rename_ext_sW` in the original).

## Validation

**Inspection only, no directory server.** No Active Directory or LDAP server was available
on this workstation, and per the security rule none was contacted. No live LDAP target was
used. Nothing below shows that a browse, an attribute read or a search returns the same rows
as the original. Validation was by inspection against the decompile plus a live check of
the GUI shell, and since 2026-11-22 by `tests\ADExplorerTests` for the value formatters,
the ADsPath building and the settings.

- **LDAP call sequence by inspection.** Connect reads the rootDSE naming contexts, browse
  runs a ONELEVEL `(objectClass=*)` search, attribute read runs a BASE all-attributes
  search, and search runs the user filter at the chosen scope. This matches the original's
  ADSI sequence.
- **Build.** MSBuild v143, Debug and Release, both x64, both clean. Release carries the
  repo-wide hardening from `Directory.Build.targets` and the static CRT.
- **Manifest.** The embedded manifest is `asInvoker` with the Common-Controls v6 dependency,
  byte-for-level identical to the original (checked with `mt.exe`).
- **GUI shell.** The window renders with the File, Edit, Favorites, Search, Compare, History
  and Help menus, the light toolbar, the path band, the tree and attribute-list splitter and
  the status bar. The `ToolbarWindow32` empty area reads `240, 240, 240`.
- **Geometry.** Superseded 2026-11-22 by the F3a section below. First launch was
  `372 x 340` pixels, the MAIN template of `237 x 173` dialog units centered on the work
  area, where the original opens at 1712 x 915 on a 2560 x 1440 screen (G2-N1, now closed).
  With the same saved placement both open at the same rectangle.
- **Connect dialog.** Renders `Connect to Active Directory` with the server, user and
  password fields and the snapshot and save controls, matching the original CONNECT template.
- **About credit.** Renders `Independent source-accurate recreation of AD Explorer by
  Sysinternals, through reverse engineering and rewritten in modern C++20 & WTL 10.` and
  `Author: 0xntpower`.
- **EULA.** `-accepteula` records `HKCU\Software\Sysinternals\Active Directory
  Explorer\EulaAccepted = 1`, verified in the registry.

## Refactor: window-class bodies split into .cpp units (2026-11-18)

Behaviour-preserving code motion, matching the WinObj split in commit 47e1349.

- `MainFrame.h` now carries only the class shape, the member variables, the message map,
  `DECLARE_FRAME_WND_CLASS` and the method declarations. Every `CMainFrame` method body
  moved verbatim to the new `MainFrame.cpp` in the same order, dropping `override` and
  `static` on the out-of-line definitions while the declarations keep them. The header
  went from 634 to 149 lines, and `MainFrame.cpp` is 594 lines.
- `AdClient.h` is a class with inline method bodies, so it got the same treatment. The
  non-template `ad::Client` members moved to the new `AdClient.cpp` (299 lines), while the
  structs, the inline free helpers in `ad::detail`, the trivial accessors and the template
  `Bind` stay inline in the header. The header went from 615 to 311 lines. The header no
  longer defines `WIN32_LEAN_AND_MEAN`, so a primary unit that includes it first still
  binds the full OLE surface `activeds.h` depends on, matching the AdRestore recreation.
- `MainFrame.cpp` and `AdClient.cpp` were added to `ADExplorer.vcxproj`. The thin entry
  `ADExplorer.cpp` is unchanged apart from the HRC clang-format pass over `src/ADExplorer`.
- Both x64 configurations rebuild clean with MSBuild v143 after the move.

### Re-validation after the split

No Active Directory or LDAP server was contacted. The rebuilt Release binary was launched
read-only, the connect fields left blank, and nothing was connected or modified.

- The main window renders at `372 x 340` pixels with the config cleared, matching the
  first-launch geometry. The child controls enumerate as `ToolbarWindow32`,
  `msctls_statusbar32`, the path `Edit`, `SysTreeView32`, `SysListView32` and `SysHeader32`,
  so the toolbar, status bar, path band, tree and attribute list all build.
- The `ToolbarWindow32` child, found with `FindWindowExW(frame, 0, "ToolbarWindow32", null)`,
  reads `240, 240, 240` across its empty area, so the light-mode toolbar fix survives the move.
- The connect dialog renders with the title `Connect to Active Directory` and the server,
  user and password fields, left empty.
- The `ldap_modify` write path (`ad::Client::ModifyAttribute`) stays unwired and is never
  called from the GUI, so no directory object can be changed.

## Security note

Directory contents are sensitive. This recreation browses and reads only, never modifies,
creates or deletes, and was validated without touching any real directory.

## Review fix pass (2026-11-22)

Rows from `.full-review\fix-index.md`, group G2. No directory server was contacted.

- **Settings (A-M2).** Placement and splitter position move from `ADExplorer.ini` beside
  the exe to the original's `HKCU\Software\MSDART\Active Directory Explorer`, values
  `ExplorerPos` and `ExplorerSplit`, through `Settings.h` and the shared `RegKey`. With one
  seeded key the original and the recreation open at the same 900 x 700 frame at 200,150.
  The original's `PersistantConnections` value in the same key is left alone.
- **Bind flags (S-M14).** Both binds add `ADS_USE_SIGNING | ADS_USE_SEALING`, so the
  rootDSE bind is `0xC1` and the container binds `0xE1` where the original uses `0x1` and
  `0x21`. Nothing visible changes. The unreachable `ModifyAttribute` and the WLDAP32
  import are gone.
- **Paths (S-L7).** ADsPaths are built through ADSI's `IADsPathname`, so a DN holding the
  ADSI separator binds to itself: `CN=a/b,DC=contoso,DC=com` becomes
  `LDAP://CN=a\/b,DC=contoso,DC=com` (tested).
- **SID values (S-L14).** `FormatSid` checks that the value holds the eight-byte header
  and every sub-authority its count claims before `IsValidSid`, so a short `objectSid`
  from a rogue server is shown as hex instead of being read past its end (tested on a
  guarded buffer).
- **Session bind (X-L1).** The rootDSE object stays bound for the session, so ADSI keeps
  one connection for the later binds instead of a new connection and bind per click.
- **Property names (Q-M14).** `IADs::Get` gets a real `CComBSTR` instead of a cast literal.
- **Passwords (S-M22).** The typed password is read into a buffer that is zeroed, held in
  the connect dialog and the client in strings that are wiped before they are freed or
  replaced.
- **Shared units.** EULA gate through `common\Eula.h` (A-M3), with the original's checks
  from `sub_140001F90` (HKLM and HKCU `Software\Sysinternals`, then the per-tool key) and
  the per-tool flag written on every accepted run. COM through `ComInit` (B-L2). Toolbar
  erase through `LightToolbarFrame` (A-H1).

Validation: `tests\ADExplorerTests` (48 checks in Debug, Release and Asan, plus the Analyze
build), `tests\ADExplorerTests\ui.cases.psd1` (372 x 340, toolbar 240,240,240 in dark
mode), build matrix 2 of 2 clean with hardening.

## Deviations

- 2026-11-22: settings live in the original's registry key instead of an INI beside the
  exe. Settings saved by earlier builds of the recreation are not migrated.
- 2026-11-22: the binds ask for signing and sealing (`0xC1` and `0xE1` instead of the
  original's `0x1` and `0x21`). A server that refuses sealing on port 389 would refuse
  the bind where the original connects in clear.
- Earlier: snapshots, compare, create, delete, modify, rename, favorites and history are
  out of scope (see above).

## First-launch placement (F3a, 2026-11-22)

G2-N1 closed. `sub_14001B780` reads `ExplorerPos` in WM_INITDIALOG (`0x14001DDEB`). When the
read fails it builds a WINDOWPLACEMENT itself (`0x14001DE0F` to `0x14001DEB2`): length 44,
flags 0, `showCmd` 1, both points -1,-1, and `rcNormalPosition` the rectangle 0, 0,
`GetSystemMetrics(SM_CXFULLSCREEN)`, `GetSystemMetrics(SM_CYFULLSCREEN)` passed to
`InflateRect` with each size times -0.166 truncated (the double at `0x1400799B0`). It then
reads `ExplorerSplit`, and when that fails too the splitter position is the normal width plus
one, times 0.33 (the double at `0x1400799A8`), truncated. `SetWindowPlacement` applies the
placement. The splitter (`WinSplitterClass`, `sub_14001A810`) reports and takes its bar's
left edge in the dialog's client coordinates, the same quantity the recreation keeps as its
tree width.

The recreation now does the same in `LoadConfig`: `adexplorer::DefaultPlacement` and
`adexplorer::DefaultSplit` in `Settings.h` fill whatever the key does not hold, and the
placement is applied in `OnCreate` and shown with its `showCmd`, as a saved one already was.
The creation rect from the MAIN template is kept, since the original's dialog is created at
that size before the placement moves it.

Evidence, with the MSDART key exported, cleared for each run and imported back (its values
compared before and after, unchanged):

- `tests\gui\ui-loop.ps1 -Case adexplorer` with `REWS_TARGETS`: before, rebuild 372 x 340 at
  1094, 526 and original 1712 x 915 at 424, 227. After, both 1712 x 915 at 424, 227, showCmd
  1, toolbar 240,240,240. The case now measures the original and compares the position.
- A child-window probe on the hidden desktop: the original's splitter bar spans x 565 to 568,
  the rebuild's tree ends and its bar starts at x 565. Both clients are 1696 x 856.
- `ADExplorerTests` checks the two constants against the original's bit patterns, the
  2560 by 1369 full-screen case (424, 227, 2136, 1142, split 565), a 1920 by 1017 case and
  the zero case.

Proven against the original, so no deviation entry. Still different, not changed here: the
original's toolbar band is 30 px high where the rebuild's is 25, its path row has a `Path:`
label with the edit from x 38, and its bar is 3 px wide where the rebuild's is 5.
