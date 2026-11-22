# FileTypesMan -- reverse-engineering notes

Target: `targets/filetypesman-x64/FileTypesMan.exe` -- NirSoft FileTypesMan v2.01, x64 PE,
Unicode, not packed. sha256 `c3c83dfa2a38e7ab5fe4e69f85001001c8832aa032ed28a5098bc4679d3ced42`,
md5 `b4cf61985833ae004b4b9b9dabb05d48`. Image base 0x140000000. 465 functions, 276 strings.
Engines used -- IDA idalib session `filetypesman` as the primary decompiler, rea to Ghidra
12.1.2 snapshot `analysis/snapshots/filetypesman.snap` as the cross-check. rea confirmed the
same binary (sha256 match, pe, x86_64) and the function inventory.

FileTypesMan manages the file-type and extension associations held in `HKEY_CLASSES_ROOT`.
The main window has two stacked list panes. The upper pane lists every extension and
registered type, the lower pane lists the shell verbs (actions) of the selected type.

## Entry / startup
- `start` @0x14001bda0, standard msvcrt CRT, then `wWinMain`.
- Command line is parsed with `__wgetmainargs`. `/savelangfile`, `/nosaveload`, the `/s*`
  export switches and `/SelectedExt` are handled before the window is built.
- Main window build in `sub_140010910` (WM_CREATE) -- menu 102, an 8-image toolbar from
  bitmap 104 via `CreateToolbarEx`, a status bar, and two `SysListView32` controls
  (0x103 upper, 0x104 lower). The config is loaded from `FileTypesMan.cfg`.

## Core data model -- the HKCR scan
The driver `sub_14000291C` runs three enumerators in order.

### 1. Extensions, pseudo types and URL protocols -- `sub_1400083FC`
Enumerates every `HKEY_CLASSES_ROOT` subkey. A subkey is taken when it starts with `.`
or equals `folder`, `directory`, `drive` or `*`. When the key is `directory` the extra
pseudo type `Directory\Background` is added. A subkey with no `.` that carries a
`URL Protocol` value is emitted as a URL-protocol record (shown only when the
`ShowURLProtocols` option is on, which is off by default).

### 2. SystemFileAssociations -- `sub_140008170`
Enumerates `HKCR\SystemFileAssociations`. Only subkeys with no `.` at all are emitted
(the perceived-type groupings such as `audio`, `image`, `text`). Their name goes in the
Type Name column and the Extension column stays empty. The `.ext` subkeys are skipped
because the plain HKCR extension row already covers them.

### 3. Applications -- `sub_140007FC8`
Enumerates `HKCR\Applications`, taking each app key that has a `Shell` subkey. The app
key name goes in the Type Name column and its default value in the Description column.

### Per-type reader -- `sub_140007BCC` and the class reader `sub_140007A80`
For an extension the ProgID comes from the extension key default value, resolved through a
`CurVer` redirect. The class fields are read from that ProgID class, or from the extension
key itself when the extension has no ProgID. A Vista-plus UserChoice ProgID is read from
`HKCU\...\Explorer\FileExts\<ext>\UserChoice\Progid`. When a UserChoice is present it
overrides the class fields through `sub_140008A28`, but only the values it actually defines
replace the ProgID values (a missing value leaves the ProgID value in place). The registry
key owner comes from the key security descriptor through `LookupAccountSidW` (`sub_14001886C`),
formatted `domain\name`.

Field sources recovered:

| field | source |
|-------|--------|
| Extension | the HKCR subkey name |
| Type Name | extension default value (ProgID), CurVer resolved |
| Description | class key default value |
| MIME Type | value `Content Type` of the extension key |
| Perceived Type | value `PerceivedType` of the extension key |
| In New Menu | `ShellNew` subkey carries a `NullFile` value |
| Excluded | `EditFlags` bit 0 (FTA_Exclude) |
| Always Show Extension | value `AlwaysShowExt` present on the class |
| Flags | value `EditFlags` on the class (read as 4 raw bytes, REG_DWORD or REG_BINARY) |
| Browser Flags | value `BrowserFlags` on the class |
| Default Icon | default of the class `DefaultIcon` subkey |
| Modified Time | last-write time of the extension key |
| File Type Group | Standard, Perceived Type, URL Protocol or Application |
| User Choice | UserChoice ProgID |
| Icon Handler CLSID | default of the class `ShellEx\IconHandler` subkey |
| Product Name / Version / Description / Company | version info of the Default Icon file |
| Registry Key Owner | account that owns the key |

### Action reader -- `sub_140009578` and `sub_140009230`
For the selected type the actions come from `<class>\shell`. The shell key default value is
the default verb. Each verb subkey yields one record. The command line is read from
`shell\<verb>\command` and resolved to a process filename by `sub_14000902C` (handles
rundll32, quoted paths, `.exe` and `.dll` detection, environment expansion, and a trailing
resolution of a bare filename against the system directory). DDE fields come from the verb
`ddeexec` subkey. A caption that starts with `@file,-id` is replaced by the resource caption
when the `Extract Resource Captions` option is on. Actions are also read from
`SystemFileAssociations\<ext>\shell` for a normal extension.

Action field sources: Name (verb subkey), Caption (verb default value, falling back to the
verb name), Default (verb equals the shell default), Disabled (`LegacyDisable` value present),
Extended (`Extended` value present), Icon (`Icon` value), Last Modified (newest of the verb
and command key times), Registry Key (`HKEY_CLASSES_ROOT\<class>\Shell\<verb>\Command`),
Product columns (version info of the process filename), Registry Key Owner (key owner).

## Upper pane columns (20, table `unk_140023230`, all visible by default)
Field index matches the getter order. Titles from STRINGTABLE 1001..1021.

| # | title | width |
|---|-------|-------|
| 0 | Extension | 110 |
| 1 | Type Name | 130 |
| 2 | Description | 150 |
| 3 | MIME Type | 100 |
| 4 | Perceived Type | 110 |
| 5 | In New Menu | 90 |
| 6 | Excluded | 90 |
| 7 | Always Show Extension | 90 |
| 8 | Flags | 100 |
| 9 | Browser Flags | 100 |
| 10 | Default Icon | 250 |
| 11 | Modified Time | 120 |
| 12 | File Type Group | 90 |
| 13 | User Choice | 90 |
| 14 | Icon Handler CLSID | 150 |
| 15 | Product Name | 150 |
| 16 | Product Version | 120 |
| 17 | Product Description | 150 |
| 18 | Company Name | 120 |
| 19 | Registry Key Owner | 150 |

The In New Menu, Excluded and Always Show Extension columns render `*` when true and empty
when false.

## Lower pane columns (20, table `dword_1400235F0`, all visible by default)
Titles from STRINGTABLE 1101..1120. Field 10 keeps the original STRINGTABLE title and
carries the DDE Topic value.

| # | title | width |
|---|-------|-------|
| 0 | Name | 100 |
| 1 | Caption | 130 |
| 2 | Default | 70 |
| 3 | Disabled | 70 |
| 4 | Last Modified | 120 |
| 5 | Command-Line | 350 |
| 6 | Icon | 250 |
| 7 | DDE Message | 100 |
| 8 | DDE Application | 100 |
| 9 | DDE Ifexec | 100 |
| 10 | Select executable file | 100 |
| 11 | Process Filename | 240 |
| 12 | In SystemFileAssociations | 100 |
| 13 | Registry Key | 350 |
| 14 | Extended | 80 |
| 15 | Product Name | 150 |
| 16 | Product Version | 120 |
| 17 | Product Description | 150 |
| 18 | Company Name | 150 |
| 19 | Registry Key Owner | 150 |

The Default, Disabled, In SystemFileAssociations and Extended columns render `Yes` or `No`.

## Config -- `FileTypesMan.cfg`, section `[General]`
The config is an INI file next to the executable, not a registry key, in the same style as
the other modern NirSoft tools. Written and read by `sub_140001F84` (per-value settings),
`sub_14000C910` (column layout) and `sub_140015148` (window placement). Value names and
defaults recovered:

`ShowGridLines` 0, `SaveFilterIndex` 0, `ShowInfoTip` 1, `DontLoadIcons` 0,
`BlackBackground` 0, `DontLoadHangIcons` 1, `VerSplitLoc` 21844, `MarkDisabledActions` 1,
`AutoDesktopRefresh` 1, `ShowURLProtocols` 0, `ExtractResourceCaption` 1,
`ShowApplicationsTypes` 1, `RemoveExtensionDot` 0, `AddExportHeaderLine` 0,
`MarkOddEvenRows` 0, `NoIconsExt` (default `.appref-ms`), `MainFont` (92-byte LOGFONT),
`SelectedExt` (last selected extension). Plus `WinPos` (window placement),
`Columns` and `Sort` (upper pane), `ActionsColumns` and `ActionsSort` (lower pane).
`/nosaveload` disables load and save.

## Export and command line
Formats and the save-dialog filter order from STRINGTABLE 501..507 -- Text, Tab delimited,
Tabular, HTML Horizontal, HTML Vertical, XML, Comma delimited. The save title is
`Select a filename to save` and the report title is `File Types List`, for the actions
pane too. (Superseded 2026-11-22: only the comma format is in the system ANSI code page.
Every other format is UTF-16LE with a BOM, see the 2026-11-22 section.) CRLF line endings
and no header line by default.

CLI save-and-quit switches -- `/stext`, `/stab`, `/scomma`, `/stabular`, `/shtml`,
`/sverhtml`, `/sxml`, each followed by a filename (an empty name writes to stdout). `/sort`
takes a column index or title with an optional `~` for descending and may repeat. `/nosort`
saves unsorted. `/SelectedExt <ext>` selects the extension in the upper pane, and combined
with an `/s*` switch it exports the actions of that extension. `/savelangfile` writes the
translation template. Option switches `/DontLoadIcons`, `/MarkDisabledActions`,
`/AutoDesktopRefresh`, `/ShowURLProtocols`, `/ExtractResourceCaption`,
`/ShowApplicationsTypes` each take `0` or `1` in the original. The rebuild parses only
`/ShowURLProtocols` and `/ShowApplicationsTypes`. The other four switches are not parsed,
and those options come from `FileTypesMan.cfg` only (D-M8).

## Menus, toolbar, dialogs
Main menu 102 with File, Edit, View, Actions, Options and Help. Context menus 104 (types)
and 111 (actions). Accelerators 103. The 8-image toolbar (bitmap 104, 128x16) holds Save,
Refresh, Copy, Properties, Find, two Sort-By buttons and Exit, loaded with
`LoadToolbarImageList` so the strip is masked and renders as icons. Dialog templates
recovered -- Properties 105, Exception 107, Edit File Type 109, Edit Action 110, About 112,
Replace File Type 113, Select Process 114, Send Report 115, Column Settings 1096.

## Recreation
Clean C++20 plus WTL under `src/FileTypesMan/`, reusing the extracted resources
(`res/FileTypesMan.rc`). Builds to `FileTypesMan.exe` for x64 in both Debug and Release.
Layout files -- `FileType.h` and `FileAction.h` (records and getters), `Columns.h` (both
column tables), `FileTypeEnumerator.cpp` (the three HKCR walkers plus the action scan),
`Export.cpp` (the seven formats), `Dialogs.h` (About, Properties, Column Settings, a small
input prompt), `MainFrame.h` (two-pane splitter window, toolbar, status bar, config,
commands) and `FileTypesMan.cpp` (entry point and command line). The list panes are
owner-data, which displays identically to the original and scales to the full key set.

## Validation
The original and the rebuild were run with `/scomma` and the outputs compared row by row.

- Types list -- 1212 rows from each, a 100 percent identity match (zero rows missing, zero
  extra). 1182 of 1212 rows match on every column (97.5 percent). The 30 rows that differ
  fall in two columns only.
  - MIME Type, 8 rows. All are Office Open XML types whose value is longer than the
    original's 63-character field, so the original drops them. The recreation keeps the full
    value, the fixed-buffer-truncation improvement the guide allows.
  - Product columns, 22 rows. These are file-type icons whose version info the original does
    not load (mostly the Windows Compressed Folder handler `zipfldr.dll`). The recreation
    reads version info from every resolved Default Icon file.
- Actions list -- `/SelectedExt .txt`, `.html` and `.reg` exported from both tools are
  byte-identical, including the multi-verb `.reg` type (edit, open with the `Mer&ge` caption,
  preview and print) with matching commands, process filenames, registry keys and owners.

The GUI was launched and its top strip checked. The toolbar renders its icons rather than a
dark box, the menu and both panes are in place, and the upper pane shows the recovered columns
in the recovered order. Measured 2026-11-22 on a private desktop of the elevated batch runner,
both started with `/nosaveload` and read 20 seconds later: the frame is 640 x 480 and the
splitter bar 4 pixels in both. The rebuild's panes are 121 and 247 pixels tall with 1209 rows
in the upper one. The original's upper pane was 0 pixels tall and the lower 364, with 1177 or
1178 rows in the upper one over three runs. The build from before this pass measured the same
as the rebuild, so this is not new. Whether the original was still loading at 20 seconds, and
where it puts the bar without `/nosaveload`, is open.

## Deviations
- The config store is `FileTypesMan.cfg` rather than a `HKCU\Software\NirSoft` key. v2.01
  uses the INI file, matching the other modern tools. The recovered value names are listed
  above.
- The MIME Type column keeps full values where the original truncates at 63 characters.
- The list panes are owner-data where the original inserts items. The display is identical.
- (Superseded 2026-11-22: the project builds with v143 from VS 2022 Community, which has ATL.
  See the toolset line in README.md.) The build uses the v145 toolset (`14.51.36231`) because
  the v143 default toolset on this machine no longer has ATL installed. The project keeps
  `v143` like its siblings and builds with `/p:PlatformToolset=v145`.
- Writes implemented -- New File Extension, Delete Selected Extensions, Delete Selected
  Actions and the RegEdit jumps. The Edit File Type and Edit Action write dialogs, Replace
  File Type, the Send Report over sockets to extension.nirsoft.net, Run As TrustedInstaller
  and the font and icon pickers are present in the menu but not wired in this build.

## Status
Data model and presentation fully recovered and validated. Both panes reproduced. Debug and
Release x64 built. The extension enumeration matches the original one for one across 1212
rows and the action enumeration matches byte for byte on the extensions tested.

## Fidelity and HRC pass

Config storage. The original persists to FileTypesMan.cfg next to the executable, section
[General], through GetPrivateProfileString and WritePrivateProfileString. There is no
Software\NirSoft config key. The only Software paths in the binary serve HKCR data and the
regedit jump, not settings. The recreation already stores its config in FileTypesMan.cfg
[General] with the recovered value names, so it matched and was left unchanged.

HRC v1.1 light touch. Already clean. No bare NULL, and the column kind field is a plain
LVCFMT integer rather than an unscoped enum, so no enum class change applied. No source edit
was needed.

Rebuild and re-validation. Debug and Release x64 rebuilt clean with the v143 toolset. The
ToolbarWindow32 empty area reads 240,240,240. The source is unchanged, so the earlier 1212
row /scomma match and the geometry result still hold.

## MainFrame split into header and source

MainFrame.h carried the whole CMainFrame window class with every method body inline, 851
lines. The bodies moved out to a new MainFrame.cpp, leaving the header with the class shape
only: the members, the DECLARE_FRAME_WND_CLASS macro, the message map, the AppOptions struct
and the method declarations. The header is now 217 lines. MainFrame.cpp is 1114 lines after
the HRC clang-format pass, 33350 bytes. This is behaviour-preserving code motion in the WinObj
pattern. MainFrame.cpp was added to the project ClCompile group. The out-of-line definitions
drop override and static and keep const, in the same order as the header.

Re-validation after the split:

- Both x64 configs rebuilt clean with the VS 2022 Community MSBuild at the v143 toolset.
- The /scomma export of the full type list is byte-identical between the pre-split and the
  post-split Release binary. Each writes 1212 rows with sha256
  `9DF070F335C49BA14FF0D0F78D049F9301A19767D729AE3C355A1A6DE75BD3EB`. The export path in
  FileTypesMan.cpp calls no CMainFrame method, so the move cannot reach it, and the byte match
  confirms that. The pre-split binary was built from the original 851-line header in an
  isolated copy of the working tree.
- The elevated GUI, launched read-only with /nosaveload through the broker, loads the upper
  file-type list with 1212 rows, the same count as the export. The lower actions pane is empty
  until a type is picked, as in the original.
- Window geometry is 640x480, matching the original CreateWindowEx default with the config
  cleared.
- The ToolbarWindow32 empty area reads 240,240,240 under elevation, so the light-toolbar fix
  holds after the split. The band renders its 8 icons rather than a dark box. An elevated
  helper routed the capture, since a medium integrity session cannot PrintWindow an elevated
  window.

## Recreation credit (2026-11-18)

Commit 888668b replaced the nirsoft.net link in the HTML credit line with a link to this
repository. That is the one intended byte difference in the HTML reports. The settings stay
in `FileTypesMan.cfg`, no registry key is involved.

## Review fix pass (2026-11-22)

Rows N-M3, N-L6, A-M1, S-L24, S-M4, S-M16, O-H3, D-M8, D-M4, B-L5, Q-M18, 1A-L4, S-M7, S-L9,
T-H5, B-M3, B-L12, A-H1, Q-M13, D-H1 and D-M11 of the review.

What the original writes, captured 2026-11-22 from an elevated batch on a private desktop,
every format for the types list and for the actions of `.txt` and of a synthetic `.rewsg5`
seeded under `HKCU\Software\Classes` and removed afterwards:

- The comma format is in the ANSI code page with no BOM. Every other format is UTF-16LE with
  a BOM. The rebuild wrote them all in ANSI.
- Text: a 50-character `=` rule, each field as the title padded to 18 then `: ` and the value,
  the rule again and a blank line. Tab: every field followed by a tab, the last one too.
- HTML: the HTML 3.2 template with `<th>` header lines, `<td bgcolor=#FFFFFF nowrap>` cells,
  the `nbsp` entity for an empty cell, `&`, `<`, `>` and `"` escaped, `</table>` and `</body></html>`
  at the end. The vertical form opens one `<table border="1" cellpadding="5">` per record and
  closes it with `</table><p>`. XML: `<?xml version="1.0" ?>`, no indentation, the elements
  named after the lowercased titles with spaces as `_`.
- Both panes are titled `File Types List`, the actions report too, and the XML root of both is
  `file_types_list`.
- Tabular: fixed column widths per column (20 characters plus one space for every types
  column, others for some action columns), not recovered in this pass.
- A fullwidth `＜x-inj＞` in a value stays fullwidth in the UTF-16 formats. Only the comma
  format, which has no markup, turns it into `<x-inj>` through best fit.
- The splitter bar between the panes is 4 pixels.

Code:
- **Exports (S-M16, T-H5, Q-M13, S-L10).** `Export.cpp` writes the layouts above, the markup
  formats in UTF-16LE with a BOM, so no best-fit step can turn a fullwidth character into
  markup after escaping. HTML and XML escaping go through `rews::EscapeHtml` and
  `rews::EscapeXml` with the original's set, and XML drops C0 controls other than tab, CR and
  LF. Every write goes through `rews::WriteAll` and reports failure. Tabular keeps the
  rebuild's own widths in the new encoding.
- **Writes (A-M1, S-L24).** `DeleteExtensionKey`, `CreateExtensionKey` and `DeleteActionKey`
  in `FileTypeEnumerator.cpp` return the registry error, refuse anything that is not a `.ext`
  key or an action subkey, and the frame shows the first failure with its system message.
  After a delete or a new extension only the touched records are re-read (N-M3).
- **Scan (Q-M18, N-M3).** Refresh runs on a `std::jthread` and hands its records back with
  `rews::PostOwned`. Version info is read once per resolved file per scan, URL protocol keys
  are read only when they are shown, and sorting formats each row's key once.
- **Registry reads (N-L6).** `RegKey::queryString` reads into a 256-character stack buffer
  first and takes the sized read only for a longer value or an odd byte count, and
  `hasValue` asks for the type only. The tool keeps its own `RegKey`: the shared one reads
  every string twice (request filed).
- **Other.** RegEdit starts by its full Windows-folder path (S-M4). The splitter has
  `SPLIT_FIXEDBARSIZE` and a 4-pixel bar (O-H3). The `GetVersionExW` Vista check is gone,
  UserChoice is always read, and the SID-name cache is per thread now that the scan has its
  own (B-L5). `InitCommonControls` removed. Clipboard through `rews::CopyTextToClipboard`
  (1A-L4), the temp HTML report through `rews::CreateTempReport(L"ftm")` (S-M7), every
  `wsprintfW` through `rews::FormatW` or a bounded `swprintf_s` (B-M3), a Find dialog that
  fails to open is deleted (B-L12). The INI helpers read and write through `cfgini` (A-H1), the
  blobs keep their local writer with no trailing space. No CSV formula option (S-L9, lead decision).

Deliberate deviation (2026-11-22, S-L24): a failed delete or create shows "Cannot <action>
<name>." with the system message. The original reports nothing.

Fidelity restored (2026-11-22): the encodings, the Text, Tab, HTML and XML layouts and the
actions report title now match the original. Before this pass only the comma format had been
compared.

Not fixed, recorded (all of it settled in the F3b cleanup pass below, the MIME rows as a
deliberate deviation). The whole types export of 2026-11-22 against the original's, row by row
(same 1209 rows, same order for every row with an extension), differs in 72 rows, all of them
the same in the build from before this pass:
- 42 rows with no extension (the Applications and perceived types) are the same set in
  another order. They tie on the empty sort text, and the original breaks the tie its own way.
- 8 rows: the original leaves a MIME type longer than its 63-character field empty (`.docx`,
  `.dotx`, `.potx` and others, 65 to 73 characters), the rebuild shows it.
- 22 rows: the original leaves the four Product columns empty where the rebuild fills them
  from the handler's version info (`.7z`, `.bz2`, `.cpio` and other `zipfldr.dll` types).
- The Tabular column widths (needs the original's width table), and the pane heights and row
  count of the original's GUI under the Validation section.

Validation (all through quietrun or the elevated batch runner on a private desktop, no
dialog, no timeout):
- `tests\FileTypesManTests`: Debug, Release and Asan x64 pass, Analyze builds. `RegKey`
  against the old two-call read on 10 kinds of value (long, odd-length, unterminated,
  embedded NUL, expand, DWORD, default, empty) in a test key, the three writes on a test key
  under `HKCU\Software` including their error codes, the layouts above, the hostile sentinels
  (no raw markup, strict XML, the fullwidth sentinel intact), and failed writes.
- `tests\FileTypesManTests\integration.ps1 -Elevated` with REWS_TARGETS: the `.txt` and
  `.rewsg5` action exports and the `.rewsg5` types row are the same as the original's in the
  text, tab, HTML, vertical HTML, XML and comma formats, link aside. The GUI's splitter bar is
  4 pixels on both, and the rebuild's worker scan fills 1209 rows.
- The comma export of the whole list is line for line the same as the pre-change build's,
  the seeded row's time aside.

## Cleanup pass (2026-11-22, F3b): the 72 rows, Tabular and the pane split

IDA on `FileTypesMan.exe` (a copy of the database, the shipped one has a stale unpacked set
beside it). Captured from the original in one elevated batch on a private desktop, with
synthetic `.rewsf3b` and `.rewsf3c` associations under `HKCU\Software\Classes`, removed
afterwards.

- **Sort and the 42 tied rows.** `sub_14000F1B8` sorts with the msvcrt `qsort` over the
  records in their current order. `CompareFunction` tries each sort key in turn
  (`sub_14000F080`): the record compare at vtable slot 1 first, which is `CompareFileTime`
  for the Modified Time column of types (11) and the Last Modified column of actions (4), and
  `_wcsicmp` on the column text otherwise, negated for a descending key. Rows that tie on
  every key are left where `qsort` puts them, which is why the 42 rows with no extension came
  out in another order from the rebuild's stable sort. `SortRowsLikeOriginal` (`Columns.h`)
  now does the same with `qsort_s`. FileTypesManTests checks it against the `qsort` exported
  by `msvcrt.dll` on tie-heavy lists of up to 1209 rows. The export, the GUI sort and `/sort`
  all go through it, and the time columns now sort by time instead of by their text.
- **Product columns, the 22 rows.** In `sub_140003018` the Default Icon names a file only when
  it has a comma: it is cut at the last comma, a leading quote drops the text from the last
  quote on, the environment strings are expanded, a path with a backslash goes through
  `GetLongPathNameW`, and a bare name is put in the system folder only, existing or not. The
  `zipfldr.dll` types have `C:\WINDOWS\system32\zipfldr.dll` with no comma, so the original
  reads no version info for them. The rebuild stripped a numeric index if there was one and
  tried the Windows folder after the system folder. `TypeVersionFile` now follows the
  original for type rows. Action rows keep their own path (the process filename), which
  already matched.
- **Tabular.** `sub_14000DD2C` writes each field as `%-W.Ws ` with W from the +36 field of
  the 48-byte column entries (`unk_140023230`, `dword_1400235F0`): 20 for every types column,
  and for actions 20, except Command-Line, Icon and Process Filename 100, the four DDE
  columns 32, and In SystemFileAssociations, Registry Key and Extended 10. A value is cut at W
  characters, padded to W and followed by one space. `ColumnDef::tabular` carries the widths.
- **MIME type, the 8 rows.** `sub_140007BCC` reads `Content Type` (and `PerceivedType`) into
  a 63-character field, so a longer value fails the read and the column stays empty.
  Deliberate deviation (2026-11-22): the rebuild keeps the full value, as the guide allows
  for a fixed-buffer truncation. This is the only difference left in the whole types list.
- **The split between the panes.** `sub_14001B458` puts the bar top at
  `area * VerSplitLoc / 0x7FFF`, where the area is the client height less the toolbar and
  the status bar and one pixel for each (`sub_1400106C4` leaves a one-pixel gap under the
  toolbar and over the status bar). With the default 21844 the upper pane gets two thirds.
  After a layout or a drag the value is kept between 2000 and 30000. The rebuild used a fixed
  33 percent, so its upper pane got one third, and it neither read nor wrote `VerSplitLoc`.
  It now lays the panes out the same way (`CMainFrame::UpdateLayout`), loads and saves
  `VerSplitLoc` in `[General]` after `DontLoadHangIcons`, as the original's serializer
  `sub_140001F84` orders it, and takes a drag into the value.
- **Toolbar divider.** The original's `CreateToolbarEx` style is `0x50010900`, without
  `CCS_NODIVIDER`, so its band is two pixels taller and draws the divider. The rebuild had
  `CCS_NODIVIDER`. It now uses the original's style.
- **`/nosaveload`.** `sub_140015148` skips the whole config load, and the settings object
  (`operator new` of 0xAA0 bytes in `sub_140016F94`) is never initialised apart from
  `DontLoadHangIcons`. In practice the fresh heap is zero, so the original runs with
  `VerSplitLoc` 0 (the upper pane 0 pixels tall), `ShowApplicationsTypes` 0 (1179 rows
  instead of 1210, no Applications), `ShowInfoTip`, `MarkDisabledActions`,
  `AutoDesktopRefresh` and `ExtractResourceCaption` 0. Deliberate deviation (2026-11-22): the
  rebuild uses the documented defaults under `/nosaveload`, since the original's values are
  uninitialised memory. With the config cleared (no `.cfg`), the original uses the defaults
  and its panes are 245 and 119 pixels.

Observed and left: when `GetLongPathNameW` fails for a Default Icon path that does not exist,
the original reads the version info of whatever its stack buffer held from the previous row.
The rebuild reads none. None of the rows on this machine hit it.

Validation:

- The elevated batch, original against the HEAD build and the changed build: the types list
  in comma (default sort, `/nosort`, `/sort 11`, `/sort ~2 /sort 1`) and Tabular, and the
  `.txt`, `.reg` and `.rewsf3b` actions in Tabular. The HEAD build differed in 74, 32, 1210,
  655 and 1210 lines of the types exports and in every Tabular action line. The changed build
  differs only in the 9 rows whose MIME type is longer than 63 characters (8 real ones and
  the seed), in every export, and is identical in every actions export. The seeds pin the two
  version-info rules: `.rewsf3b` has a Default Icon without a comma (no Product columns),
  `.rewsf3c` has `explorer.exe,0`, which the original looks for in the system folder only.
- `integration.ps1 -Elevated` with REWS_TARGETS, extended in this pass: every earlier check
  passes, the whole types list in comma, Tabular and `/sort 11 /sort ~1` form is the
  original's line for line apart from the 8 long MIME types, the `.reg` actions in Tabular are
  identical, and with the config cleared both tools measure frame 640 x 480, toolbar 28
  pixels, upper pane from y 29, panes 245 and 119 pixels, lower pane ending at y 397, 1209
  rows, toolbar band 240,240,240. Before this pass the rebuild's toolbar was 26 pixels and its
  panes 121 and 247. Under `/nosaveload` the original measures 0 and 364 with 1178 rows, the
  rebuild 245 and 119 with 1209 (the deviation above).
- `tests\FileTypesManTests`: Debug, Release and Asan x64 pass, Analyze builds. New:
  `SortRowsLikeOriginal` against `msvcrt.dll`'s `qsort`, the time column, `TypeVersionFile`
  on the comma, quote, bare-name, missing-file and overlong cases, and the Tabular layout and
  width table. The batch runner's `measure` takes the tool's arguments and logs the toolbar
  height and colour and the pane positions.
- `tests\build-matrix.ps1 -Only FileTypesMan` 2 of 2 clean, hardening 2 binaries clean.