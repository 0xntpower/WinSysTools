# CredentialsFileView -- reverse-engineering notes

Target: `targets/credentialsfileview-x64/CredentialsFileView.exe` -- NirSoft CredentialsFileView v1.12, x64 PE, Unicode.
sha256 `35296e7a34688ca3e3159bcdf92b4d60ba4173a2369aca531bb7bc959f68ed9c`, md5 `a3a0e15ee3ea1dfa703ae53dae92f722`. Image base 0x140000000.
849 functions, 301 strings. Engine used -- IDA idalib session on the binary, cross-read against public DPAPI credential-file layout.

## What it does

It reads Windows Credential Manager credential files, the DPAPI-encrypted blobs under
`%LOCALAPPDATA%\Microsoft\Credentials`, `%APPDATA%\Microsoft\Credentials`, and the system
profile, decrypts each with CryptUnprotectData, and shows one row per entry with the
decrypted fields. An upper list pane holds the entries and a lower pane shows the selected
entry's decrypted bytes as a hex dump or a strings list.

## Entry / startup

- `start` @0x140001240 is the standard msvcrt CRT stub, then `wWinMain` @0x140008604.
- `wWinMain`:
  - `sub_140015C2C` init, `SetErrorMode(0x8001)`.
  - `sub_140011938(args, lpCmdLine)` parses the command line into an argument array.
  - If `/savelangfile` is present it writes the language file and exits.
  - Else `sub_14000FC24` loads an optional language file, and unless `/deleteregkey` is
    present it creates the main window via `sub_140007D74`, loads accelerators 103, and runs
    the message loop with `TranslateAcceleratorW` plus a modeless find dialog.
- `sub_140007D74` registers the class and calls `CreateWindowExW` with class and title both
  `L"CredentialsFileView"`, style 0xCF0000 (WS_OVERLAPPEDWINDOW), and X, Y, width and height
  all 0x80000000 (CW_USEDEFAULT). The recreation keeps the plain `frame.CreateEx(nullptr)`
  default rect to match.
- The readme states the Credentials Decryption Options dialog (template 113) opens at
  startup, which the recreation reproduces.

## Decode path

The DPAPI decrypt wrapper is `sub_140018D58`. It branches on the data source value at
context+2384:

- source 1, 3 or 4 use `CryptUnprotectData` directly on the running system, with optional
  token impersonation for source 3.
- source 2 ("Decrypt Credentials files of any system") uses the offline master-key path
  `sub_140017A4C`, which derives keys from the SYSTEM and SECURITY hives of an external
  drive. The strings `DPAPI_SYSTEM`, `Policy\PolEKList`, `Policy\Secrets`, `lsass.exe`,
  `Microsoft\Protect` and the manual CryptoAPI chain (CryptAcquireContextW, CryptCreateHash,
  CryptHashData, CryptDeriveKey, CryptImportKey, CryptDecrypt, all resolved by
  GetProcAddress) back that path.

### File format

`sub_140019598` reads the whole file, then scans the first 16 bytes for the start of a DPAPI
blob (`sub_1400182B4` validates a blob header). The file is a small CredentialFile header
followed by the blob. The recreation locates the blob the same way by scanning offsets 0
through 15 for the DPAPI provider GUID `df9d8cd0-1501-11d1-8c7a-00c04fc297eb` at blob
offset +4.

`sub_140019488` decrypts the located blob with the wrapper above. `sub_1400193B8` then
dispatches on the first DWORD of the plaintext. A value of 1 is the Windows XP multi-entry
layout, where each entry is length-prefixed and the walk advances by the entry size plus 16.
Any other value is the single-entry Vista and later layout.

### Decrypted CREDENTIAL structure (Vista and later)

`sub_140018E98` reads the fixed header and then walks the length-prefixed value region. The
offsets it reads match the public CREDENTIAL_DECRYPTED layout:

| offset | field | column |
|--------|-------|--------|
| 0x04 | credSize | Decrypted Size |
| 0x0C | type | Entry Type |
| 0x14 | lastWritten (FILETIME) | Modified Time |
| 0x20 | persist | Persist |
| 0x30 | Target (length-prefixed) | Entry Name |
|      | TargetAlias, Comment, UnkData | skipped |
|      | UserName (length-prefixed) | User Name |
|      | credBlobSize plus credBlob | Password |

Type maps 1..6 to Generic, Domain Password, Certificate, .NET Passport, Generic Certificate,
Domain Extended (string ids 651..656). Persist maps 1..3 to Session, Local Machine,
Enterprise (string ids 601..603). Version is XP or Vista/7/8/10 (string ids 551, 552). The
password blob is shown as UTF-16 when a high byte is zero, otherwise as ANSI, which is the
v1.12 fix for an ASCII password string.

## Columns (string ids 1001..1013, default order 0..12)

Filename, Version, Decrypted Size, Modified Time, Entry Type, Persist, Entry Name, User Name,
Password, Full Path, File Size, File Modified Time, File Created Time.

Entry Name, User Name and Password come from the decrypted structure. Modified Time is the
structure's lastWritten. The Filename, Full Path, File Size and the two file time columns come
from the credential file on disk.

## Config -- value names (storage superseded)

**Superseded 2026-11-22.** The first version of this section named the store
`HKCU\Software\NirSoft\CredentialsFileView`. The "Fidelity and HRC pass" below found that
the original keeps no registry config: the store is `CredentialsFileView.cfg` next to the
exe. The value names and defaults below still hold.

Values and defaults recovered from `sub_14001A9A8`:
MarkOddEvenRows (0), ShowGridLines (0), SaveFilterIndex (0), ShowInfoTip (1), VerSplitLoc
(0x3FFF), LowerPaneMode (1 Full Hex Dump, 2 Strings Only), ShowTimeInGMT (0), SaveFileEncoding
(0), DataSource (2), UserName, plus the folder values RegHiveFolder, ProtectFolder1,
ProtectFolder2, CredentialsFolders1, CredentialsFolders2, CredentialsFolders3, and the
column, sort and window-placement blobs Columns, Sort, WinPos. The login password is never
written to the registry in the recreation.

## Commands (menu 102, context 104, accelerators 103)

Save(40001) Exit(40002) About(40003) Refresh(40004) GridLines(40005) HtmlAll(40006)
SelectAll(40007) Copy(40008) Properties(40009) HtmlSelected(40010) ChooseColumns(40011)
AutoSize(40012) Find(40014) DeselectAll(40015) Tooltips(40022) AutoSizeHeaders(40024)
MarkOddEven(40028) DecryptionOptions(40030) ShowTimeGMT(40036) RunAsAdmin(40037)
LowerPaneHex(42501) LowerPaneStrings(42502) SaveEncoding(45700..45703).

## Toolbar (bitmap 110, 112x16 24-bit, 7 icons)

From `sub_140006AD4`, one leading separator then seven buttons: bitmap 6 Decryption Options,
1 Save, 5 Refresh, 2 Copy, 3 Properties, 0 Find, 4 Exit.

## Export / CLI

Seven formats through the older NirSoft engine: Text (/stext), Tab Delimited (/stab), Tabular
(/stabular), HTML Horizontal (/shtml), HTML Vertical (/sverhtml), XML (/sxml), Comma Delimited
(/scomma). Other switches: /nosaveload, /deleteregkey, /savelangfile, /cfg, /StartDecrypt. The
recreation also adds /selftest for the decoder self-check. The HTML report title is the list
caption "Items List" (string id 8), with the "Created by using CredentialsFileView" nirsoft
link. The XML declaration is `<?xml version="1.0" encoding="ISO-8859-1" ?>` in ANSI mode and
`<?xml version="1.0" ?>` otherwise (corrected 2026-11-22, see the F3a section).

## Manifest

The application manifest requests no execution level, so it runs asInvoker. Run As
Administrator (Ctrl+F11) relaunches the process elevated through ShellExecute runas.

## Reconstruction

Clean C++20 and WTL under `src/CredentialsFileView/`. `CredFile` holds the file parser and the
CryptUnprotectData decode. `Columns`, `CredRecord`, `Config`, `Export`, `Dialogs` and
`MainFrame` follow the TaskSchedulerView shape. The main window hosts the two panes with a
hand-laid-out horizontal splitter, the same manual layout the original uses.

### Scope boundaries

- The running-system decode path (CryptUnprotectData, data source 1, 3 and 4) is reproduced.
- The offline master-key path for data source 2 (reading external SYSTEM and SECURITY hives
  to derive the DPAPI master keys) is not reproduced. That is a full reimplementation of the
  offline DPAPI key derivation and sits outside this recreation. When CryptUnprotectData
  cannot decrypt a file, the entry is skipped, which matches how the original behaves when a
  file cannot be decrypted.
- The nested second-layer decrypt for WININETCred and Microsoft_WindowsLive data-source
  values is not reproduced.

## Validation

**Framing only (labelled 2026-11-22).** The runs in this section never decrypted a
credential file: `/selftest` starts from an already decrypted structure, and the export
check compared templates and a header-only run on an empty folder. The 2026-11-22 pass
below adds a populated decode of synthetic DPAPI-sealed files. No run has compared a
populated export with the original yet.

### Decoder self-check (pass)

`CredentialsFileView.exe /selftest` builds a synthetic decrypted Vista structure with known,
non-secret values (Entry Name SelfTestEntry, User Name SelfTestUser, password the synthetic
string SyntheticPass123, type Generic, persist Local Machine, a fixed FILETIME) and confirms
`ParseVistaEntry` decodes every column, plus that `LocateDpapiBlob` finds the provider GUID
past a 12-byte header. Exit code 0 (pass). No real credential value is read, written or shown.

### Top-strip screenshot

The screenshot this section cited is no longer kept. It showed the title bar, menu and the
light flat toolbar with the seven icons after `PinToLightMode`, side by side with the
original on an empty list. The measured value that stands in for it is the toolbar empty
area at 240,240,240 (see "Shell and layout re-validation" below).

### Launch geometry

Config cleared, then the original and the rebuild launched. Both resolve CW_USEDEFAULT to the
identical default size 1920x1023 with `GetWindowPlacement` showCmd 1. The top-left position
differs only by the operating system's per-launch cascade offset, which is expected for two
separate CW_USEDEFAULT windows. The construction geometry matches.

### Export-format fidelity (structure level)

The original has no clean headless export path and stays at the Decryption Options dialog, so
the export structure was validated against the format-string templates extracted from the
binary and the rebuild's own header-only output against an empty folder. The rebuild emits the
thirteen columns in the correct order for /scomma and /stabular, and the HTML and XML framing
matches the extracted templates: the HTML 3.2 DOCTYPE, the meta content-type, the "Items List"
title, the nirsoft "Created by using" link, the `<th nowrap>` header cells, and the XML
declaration with ISO-8859-1. No real credential data was exported, since the scan folder was
empty. (Superseded 2026-11-22 by the F3a section: the meta tag, the closed cells, the tabular
title line and the fixed ISO-8859-1 declaration were not what the original writes.)

### Build

MSBuild v143, x64, both configurations clean with 0 errors. Debug 1.27 MB, Release 466 KB with
the static CRT and the repo-wide hardening from `Directory.Build.targets` (Control Flow Guard,
CET shadow stack, EH continuation metadata, high-entropy ASLR, System32-only dependent loading,
full optimization with LTCG).

## Status

Built. Running-system decode path, parser, columns, two-pane UI, config, CLI switches and
the seven export formats reproduced. Validation is framing only up to 2026-11-22 (see the
label under "Validation"). Offline master-key and multi-user injection
paths are noted above as out of scope.

## Fidelity and HRC pass

Config storage finding and fix. The original does not use the registry for settings. In IDA
the save routine sub_14001A9A8 runs against a config object that sub_140007E14 builds from
the module path with the extension stripped and .cfg appended, writing through
WritePrivateProfileString under the [General] section. The only Software path in the binary
is Shell Folders for data folder resolution, and the RegOpenKey, RegQueryValue and
RegSetValue calls serve the offline hive decode path, not settings. The recreation had stored
settings under HKCU\Software\NirSoft\CredentialsFileView, which was wrong. It now writes
CredentialsFileView.cfg next to the executable, section [General], with the same value names,
and encodes the WinPos and Columns blobs as space separated uppercase hex bytes to match the
original. A launch and close round trip confirmed the rebuild writes a .cfg whose value name
set is identical to the original binary one for one, with no registry key created.

HRC v1.1 light touch. Config.h was rewritten for the .cfg store, using static_cast over C
style casts, nullptr, initialized variables and the nodiscard attribute on the value
returning helpers. The ColKind column enum became an enum class with its enumerator names
kept. The /deleteregkey handler now removes the .cfg file. One console write size cast became
static_cast.

Rebuild and re-validation. Debug and Release x64 rebuilt clean with v143. The decoder self
check (/selftest) passes. The ToolbarWindow32 empty area reads 240,240,240 after the startup
dialog is dismissed. The window renders at the default size with showCmd normal.

## MainFrame header and source split

Code-motion refactor following the WinObj split in commit 47e1349. The CMainFrame
method bodies moved out of MainFrame.h into a new MainFrame.cpp, so the header now carries
only the class shape. Behaviour is unchanged, and only whitespace and layout differ, from the
HRC clang-format pass over both files.

- MainFrame.h, 652 lines before and 193 lines after. It keeps the members, the
  DECLARE_FRAME_WND_CLASS macro, the message map verbatim (including the raw m_uFindMsg
  dispatch line), the static constexpr kBar, and every method declaration. PreTranslateMessage
  keeps its override on the declaration, and BuildHexDump and BuildStrings keep static on the
  declaration.
- MainFrame.cpp, new, 875 lines and 23605 bytes. It includes MainFrame.h plus the tool's own
  CredRecord, CredFile, Columns, Export, Config and Dialogs headers and the shared UiUtil, then
  the out-of-line CMainFrame definitions in source order. The override and static keywords are
  dropped on the definitions, the WTL handler signatures keep their trailing BOOL&, and the
  OnEraseBkgnd to FillFrameBtnFace and PinToolbarLight calls are byte for byte the same.
- CredentialsFileView.vcxproj gained MainFrame.cpp under ClCompile. The thin entry unit
  CredentialsFileView.cpp is left as is.

### Rebuild (pass)

MSBuild v143 with /t:Rebuild, both x64 configurations clean with 0 errors. The only warning is
the pre-existing repo-wide D9025 from the inline-depth hardening flag, which is present before
this change.

### Shell and layout re-validation (pass, no credential loaded)

The rebuilt Release binary was launched with no /StartDecrypt switch, and the startup
Credentials Decryption Options dialog was cancelled, so no decrypt ran and no credential file
was read. The empty shell was then probed over Win32:

- Frame window class CredentialsFileView renders at 1920x1023 with GetWindowPlacement showCmd
  1, the same construction geometry recorded above for the original and the prior build.
- Frame children all present and visible: ToolbarWindow32 (1904x26), msctls_statusbar32
  (1904x23), SysListView32 (1900x590) with its SysHeader32 column header (1900x24), and the
  lower Edit pane (1883x296). The hand-laid two-pane splitter layout holds.
- The toolbar child, found through FindWindowExW(frame, 0, ToolbarWindow32, null), reads
  240,240,240 in its empty band, sampled at x=1809 of the 1904 wide band, confirming the
  PinToolbarLight fix still pins the toolbar to light mode after the split.

No credential value was read, shown, logged or captured. The decoder crypto round-trip was
validated against the synthetic self-check vector originally, and this change is code motion
only, so it was not re-run against real data.

## Deviations

Collected 2026-11-22. Each entry is a deliberate difference from the original.

- `/selftest` is added by the recreation (decoder self-check, console output, no UI).
  `/savelangfile` exits without writing a language file.
- The offline master-key path (data source 2) and the nested WININETCred and
  Microsoft_WindowsLive decrypt are not reproduced (see "Scope boundaries").
- CryptUnprotectData gets `CRYPTPROTECT_UI_FORBIDDEN` (S-L22). The original passes no flags
  (`sub_140018D58`, rea), so a blob sealed with a prompt requirement would raise a DPAPI
  prompt there. Here it fails and the file is skipped, as a file that does not decrypt is.
- A file over 1 MiB in a Credentials folder is skipped before it is read (S-L23). Real
  Credentials files are a few hundred bytes.
- Scan errors show in status bar part 2 (A-M5, lead decision). A Credentials folder that
  exists but cannot be listed, or a file that cannot be opened, shows `<path>: <system
  message>`. A missing folder is not an error. Exports are unchanged, so a failed scan still
  exports what was read.
- The scan runs on a worker thread (Q-M18), and a new scan, or closing the window, stops a
  running one between files. The original scans on the UI thread.
- Show Time In GMT renders the three time columns again from the stored times (N-L8). The
  original decrypts every file again. The rows shown are the same.
- `/sxml` drops C0 control characters other than tab, CR and LF (S-L10).
- ANSI exports (SaveFileEncoding 1) narrow each cell before escaping it (S-M16). Text that
  best fit turns into markup (a fullwidth less-than sign becomes `<`) now reaches the file
  escaped. Every other byte is as before.
- The HTML report from View > HTML Report is created link-safe (`cfvXXXX.tmp.html`) and
  deleted when the tool exits (S-M7, S-M20).
- Copy keeps the text out of clipboard history and cloud clipboard (S-L34).
- The HTML credit line links to this project (see "Recreation credit").
- XML values (recorded 2026-11-22, F3a). The original runs XML values through its HTML
  escaper (`sub_140001ABC`), which writes LF as a `br` tag and U+FFB0 as the `deg` entity.
  Neither is allowed in XML, so the file would not parse. The recreation escapes XML values
  with the shared XML escaper, which keeps LF and leaves U+FFB0 alone.

## Recreation credit (2026-11-18)

Commit 888668b replaced the nirsoft.net link in the HTML report credit line and moved the
registry root to `HKCU\Software\0xntpower\<Tool>`. HTML rows in the validation tables above
predate that commit and no longer match byte for byte. The text, tab, tabular, comma and
XML formats are unaffected. CredentialsFileView keeps its settings in
`CredentialsFileView.cfg` and uses no registry key.

## Review fix pass (2026-11-22)

Rows from `.full-review\fix-index.md` (G4).

Parser (B-H2, S-L49, D-M14). Every offset read in `CredFile.cpp` goes through
`rews::ByteReader`, so a length field that claims more than the buffer holds reads empty
instead of past the end, and the bounds can no longer wrap. `CredFile.h` states the trust
contract. The decrypted plaintext and the DPAPI output buffer are wiped before they are
freed (S-L38), and the single-entry path no longer keeps a second copy.

Config (A-H1, T-M9). The original's blob writer `FUN_140011e64` (rea) prints `"%2.2X "` per
byte and then ends the string on the last space, so a blob is stored as `XX XX XX` with no
trailing space, capped at 0x2000 characters. The recreation's writer already did that, and
it keeps it. The shared `cfgini::PutBlob` keeps the trailing space, so it is not used here
(request `requests\G4.md` R1). `DefaultPath` is `cfgini::DefaultPath`, which reads the module
path at any length and never cuts at a dot in a folder name. Strings are read at any length,
so a Credentials folder path over 1,023 characters no longer comes back cut. No
original-written config fixture was captured: the original only writes its config when its
window closes, after the startup Decryption Options dialog, which needs a GUI driver on the
hidden desktop. The round trip in `tests\CredentialsFileViewTests` covers the recreation's
own writer and pins the blob form.

XML root element (fidelity, found 2026-11-22). The XML had no root element, one `<item>` per
top-level node, which no XML reader accepts. The original carries the same export engine as
VNCPassView and rdpv (the same `<%s>\r\n` and `</%s>\r\n` lines, the same `<item>` writer),
and the VNCPassView original wraps its items in a root named after the report title. The
recreation now writes `<items_list>` around the items.

Open, found 2026-11-22: the template strings in the original are the VNCPassView engine's
(`%-18s: %s`, `%%-%d.%ds `, `<th%s>%s%s%s` with no closing tag, `<td bgcolor=#%s nowrap>%s`
with no closing tag, the `%s <h3>%s</h3>` header line). The VNCPassView original wrote a `=`
rule line around each text block, headerless fixed-width tabular columns and unclosed HTML
cells with that engine, where this recreation writes a different layout. The same is likely
here, but CredentialsFileView's own output was never captured, and running the original
here would decrypt this machine's real credentials. It needs the WinLab VM with a synthetic
`cmdkey /generic` credential. (Closed from IDA by F3a, see below.)

Other changes: the three combo boxes in the Decryption Options dialog are
direct-initialised (B-M1) and the unused `bottom` local is gone (B-M2), so the project drops
`RewsPermissive` and `RewsDisableWarnings 4189` and builds at `/W4 /WX /permissive-`. The dead
`RegKey.h` copy is deleted (1B-L1). `wsprintfW` became `FormatW` (B-M3), the Find dialog is
created through a `unique_ptr` (B-L12), the save checks `FlushOk` (Q-M13), and the list no
longer copies every record (N-L3: the decoded entries are sorted in place).

Validation:

- `tests\CredentialsFileViewTests` (Debug, Release, Asan, Analyze x64), 213 checks: the
  self-check, every column of a synthetic entry, the ANSI password rule, unknown type and
  persist codes, the locator at offsets 0 to 16, every truncation of an entry on a guarded
  buffer, 3,000 hostile length mutations, the XP multi-entry walk with hostile sizes, files
  sealed by CryptProtectData (the outside answer) decoded through `DecodeFile`, a flipped
  blob byte, a missing and an oversize file, the folder scan with a stop request and an
  error case, the GMT re-render, the hostile sentinel set through both HTML formats and the
  XML in all four encodings, strict XML in ANSI mode, best fit under cp1252, the BOMs, and the
  config round trip with a 1,500-character folder.
- Baseline (HEAD) against rebuild through `/nosaveload /cfg` on synthetic files only (two
  Credentials folders both pointed at a fresh folder holding a sealed Vista entry, an XP
  file with two entries, a garbage file and a 2 MiB file): `/stext`, `/stab`, `/stabular`,
  `/shtml`, `/sverhtml` and `/scomma` byte-identical, `/sxml` differs only by the root element
  and one dropped 01 byte.
- Build: Debug and Release x64, no warnings, no opt-out left, hardening clean, `/selftest`
  exit 0 in both.

## Export layouts from the original's engine (F3a, 2026-11-22)

The original was not run. Its exports need a decrypted list, its decrypt modes either take
the login password or need elevation, and nothing showed that it could be held to a folder
holding only a synthetic credential. So, as the brief allows, the layouts were rebuilt from
IDA. The engine is the one the VNCPassView original uses, whose output G4 compared byte for
byte, in its newer Unicode form:

- Save loop `sub_14000E754`: BOM (FF FE, or EF BB BF in UTF-8), then a title line before the
  tab and comma rows. The engine constructor `sub_14000BE84` sets that flag (`+0x36C`) to 1
  and nothing clears it.
- Text `sub_14000D2E4`: a rule of 50 `=`, `%-18s: %s` per column, the rule, an empty line.
- Tab `sub_14000D414`: every field, the last one too, followed by a tab, titles first.
- Tabular `sub_14000D204`: `%-20.20s ` per column, no title line. The column table at
  `0x1400250C0` (48-byte records: index, mask 6, format 0, width, title id, three zeros, the
  nowrap flag 1, tabular width 20) gives 20 for all thirteen columns.
- Comma `sub_14000DDF4`: quoted only for a comma, a quote, CR or LF, quotes doubled, titles
  first. Unchanged.
- HTML framing `sub_14000E594` and `sub_14000CB04`: DOCTYPE, `<html><head><title>`, ` <h3>`,
  the credit line built from string 6 (`Created by using`). The charset meta tag and the
  right-to-left table come only from a language file (`sub_14000F574`), so none is written.
- `/shtml`: `<table border="1" cellpadding="5"><tr bgcolor="E0E0E0">` (`sub_14000AE24`
  returns E0E0E0), one `<th>title` line per column with no width and no font, rows of
  `<td bgcolor=#FFFFFF nowrap>value` (`sub_14000D4D4` takes a one-stop gradient of FFFFFF),
  `</table>` and `</body></html>` at the end (`sub_14000DAA4`).
- `/sverhtml` (`sub_14000CCE4`): per item `<table border="1" cellpadding="5">`, one
  `<tr><td bgcolor="E0E0E0" nowrap><b>title</b><td bgcolor=#FFFFFF nowrap>value` line per
  column, then `</table><p>`.
- HTML values (`sub_140001ABC`): ampersand, less-than, greater-than and double quote become
  entities, LF a `br` tag, U+FFB0 the `deg` entity, and a value that is empty or starts with a
  space gets a trailing `&nbsp;`.
- XML (`sub_14000C7F4`, `sub_14000CBB4`): the ISO-8859-1 declaration only in ANSI mode, the
  root `items_list` (`sub_14000B514`: space, slash, backslash and parentheses to underscore,
  then lowercase).

Changed against the earlier build: the `=` rules in `/stext`, the title line in `/stab` and
the trailing tab on every field, the fixed 20-character `/stabular` with no title line, no
meta tag, no `nowrap` or closing tags on the `th` cells, unclosed `td` cells, the vertical
title cell colour, the `&nbsp;` rule, the LF `br` tag, and the plain XML declaration outside
ANSI mode. The comma report is unchanged.

Evidence: `CredentialsFileViewTests` adds `EngineLayouts`, every format in ANSI mode on a
synthetic record (escapes, a leading space, an LF), the tabular cut at 20, the empty vertical
framing, the U+FFB0 case, the three XML declarations and the comma quoting, and updates the
tab cases. The HTML framing it expects is the one the VNCPassView original wrote with this
engine. The pre-pass and new Release builds were also run through `/nosaveload /cfg` with
every credential folder pointed at one fresh folder holding only a garbage file: the comma
file is identical, the others differ only as listed. Debug and Release x64 build clean,
hardening clean, 4 of 4 test configurations.