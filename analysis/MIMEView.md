# MIMEView -- reverse-engineering notes

Target: `targets/mimeview/MIMEView.exe` -- NirSoft MIMEView, x86 PE, **ANSI/MultiByte**, VC6-era.
sha256 `92c1320552bc27cedce33e146a25a8467bbd8b2f92ca339b7e71f19358575a7c`. Image base 0x400000.
233 functions (IDA), 227 strings. Engines used -- rea to Ghidra 12.1.2 snapshot `analysis/snapshots/mimeview.snap`, plus IDA idalib session `mimeview`.

## Entry / startup
- `start` @0x405776 -- standard VC6 CRT (`__set_app_type(_crt_gui_app)`, `_initterm`, `__getmainargs`) then `WinMain@16` @0x404d3a.
- `WinMain`:
  - `sub_404BA3(ctx)` init app context struct (~0x1B0 bytes on stack, `Param`).
  - `InitCommonControlsEx`-wrapper `sub_401733({dwSize=8, ICC=0xFF})`. On fail, MessageBox "Error: Cannot load the common control classes." (`@0x407720`), return 1.
  - `sub_402767(hInstance)` stores hInstance global.
  - `GetVersionExA` to global `VersionInformation` @0x407d38.
  - `sub_4054E8()` early init (settings / OS detect).
  - `sub_403262(lpCmdLine)` command-line parse. `dword_407DCC` holds arg count. If `>1 && sub_404C26()`, exit 0 (CLI save-and-quit path).
  - `LoadAcceleratorsA(hInst, 0x67)` to `hAccTable` @0x407d30.
  - `sub_4010E9()`, then `sub_4010FB()` returns 0 sets `dword_40831C=1` (capability flag).
  - Window build via `sub_404B43(ctx)`, `sub_404B7A(ctx)`, `sub_4046A8(ctx)` (creates main window to `hWnd`).
  - Msg loop -- `GetMessageA` plus `TranslateAcceleratorA(hWnd,hAccTable)` plus modeless find-dialog `IsDialogMessageA(sub_4024ED())`.

## Core data model -- the MIME record (1108 bytes / 0x454)
Built by **`sub_40391E(ctx)`**, the central routine:
```
open HKEY_CLASSES_ROOT\MIME\Database\Content Type   (sub_4013FA, KEY_READ 0x20019)
for each subkey <contentType> (RegEnumKeyEx wrapper sub_40531A):
    open subkey
    rec = zeroed 1105B
    sub_402A98(rec, <contentType>, 64)              -> +0   MIME type name
    RegQueryValueEx "Extension" -> rec+65  (16B)    -> +65  file extension, e.g. ".pdf"
    RegQueryValueEx "CLSID"     -> rec+408 (64B)    -> +408 CLSID string
    sub_40150B(rec)   CLSID-key enrichment
    sub_401614(rec)   extension/ProgID enrichment
    sub_4038DB(ctx, rec)  append rec to dynamic array (ctx+32=ptr, ctx+36=count, elem 1108)
```

### Record field map (offset : field : source)
| off  | field               | source |
|------|---------------------|--------|
| +0   | MIME content type   | subkey name under `MIME\Database\Content Type` |
| +65  | Extension           | value `Extension` of the content-type key |
| +82  | CLSID class name    | default value of `HKCR\CLSID\<clsid>` |
| +147 | InProcServer32 DLL  | default of `HKCR\CLSID\<clsid>\InProcServer32` (260B) |
| +408 | CLSID               | value `CLSID` of the content-type key |
| +473 | ProgID              | default of `HKCR\CLSID\<clsid>\ProgID` (32B) |
| +506 | Version             | default of `HKCR\CLSID\<clsid>\Version` (32B) |
| +539 | shell open command  | from ext to ProgID key `shell\open\command` default (280B) |
| +820 | DefaultIcon         | from ext to ProgID key `DefaultIcon` default (280B) |
| +1104| flag (DWORD)        | default 1, set 0 when `EditFlags` present AND bit 0x10000 set |

- `sub_40150B(rec)` opens `HKCR\CLSID\<rec.CLSID>` (`sub_4014B9`, via `sprintf("CLSID\\%s")`), reads InProcServer32 / Version / ProgID / default name.
- `sub_401614(rec)` -- `sub_401415` opens `HKCR\<rec.Extension>`, reads its default (ProgID), opens `HKCR\<ProgID>`, reads `EditFlags` (to flag), `shell\open\command`, `DefaultIcon`.

### Registry helper layer (generic, reused across NirSoft tools)
- `sub_4050F6` is RegOpenKeyEx. `sub_405136/40515C/405180` are RegQueryValueEx (dword / string / other).
  `sub_40531A` to `sub_40519D` is RegEnumKeyEx. `sub_4052D0` opens subkey and reads a named value. `sub_40526D` is RegQueryValueEx by name.
- Config root `Software\NirSoft\MIMEView` (@0x407764) via RegCreateKeyEx / RegSetValueEx / RegQueryValueEx.

## UI (to confirm when building)
- Main window -- ListView (report) plus toolbar (`CreateToolbarEx`) plus status bar (`CreateStatusWindowA`) in `sub_4046A8` / `sub_404B43` / `sub_404B7A`.
- Menu / accels / dialogs in `.rsrc` (accel id 0x67). Export via `GetSaveFileNameA` (txt/csv/html/xml). Find via `FindTextA` (modeless, `sub_4024ED`). Icons via `ExtractIconExA`. Clipboard copy. Properties dialog `DialogBoxParamA` (`DialogFunc`).
- Columns and listview fill live in the window-build cluster. TODO -- pull column titles and the field-to-column map from the column-init and ShowRecords functions.

## Columns (sub_4016AC field map + titles, default width 120, stored col8..col0)
| # | Title          | record field | offset |
|---|----------------|--------------|--------|
| 0 | Content Type   | MIME type    | +0    |
| 1 | Extension      | extension    | +65   |
| 2 | Plugin Name    | CLSID default name | +82 |
| 3 | Plugin Version | CLSID\Version| +506  |
| 4 | Plugin ProgID  | CLSID\ProgID | +473  |
| 5 | Plugin File    | InProcServer32 | +147 |
| 6 | Plugin CLSID   | CLSID        | +408  |
| 7 | File Dialog    | flag Yes/No  | +1104 |
| 8 | Open Command   | shell\open\command | +539 |

DefaultIcon (+820) is used only for the per-row small icon (ExtractIcon), not a column.

## Config -- the original's `HKCU\Software\NirSoft\MIMEView` (sub_40545B)
`WinPos` (WINDOWPLACEMENT 44B), `Columns` (column-manager blob), `Sort1` (DWORD sort col), `ShowGridLines` (DWORD, default 1). `/noloadsettings` deletes the key first. The recreation writes the same value names under `HKCU\Software\0xntpower\MIMEView`, see Deviations.

## Commands (menu 102 / context 104 / accel 103), IDs 40001..40029
Save(40001) Exit(40002) About(40003) Refresh(40004) EnableFileDialog(40006) SelectAll(40007) Copy(40008) Properties(40009) DisableFileDialog(40010) Find(40011) ShowGridLines(40012) ChooseColumns(40013) AutoSizeCols(40015) HtmlHorizontal(40028) HtmlVertical(40029).

## Export / CLI
Formats -- Txt, Tab delimited, Tabular, HTML Horizontal, HTML Vertical. Save title "Select a filename to save". HTML report title "Internet Explorer MIME Types".
CLI save-and-quit switches -- `/stext /stab /stabular /shtml /sverhtml <file>`, plus `/noloadsettings`. Toolbar buttons Save/Refresh/Copy/Properties (bitmap 104). Status "%d item(s)" + ", %d Selected".
Enable/Disable File Dialog -- flips the EditFlags "file dialog" bit of selected types (prompts "Do you want to enable/disable the file dialog in the selected MIME types ?").

## Status
Data + presentation fully recovered. Reconstructing as clean C++20 + WTL, reusing extracted resources (res/MIMEView.rc).

## Fidelity and HRC pass

Config storage. The original keeps settings in the registry under `HKCU\Software\NirSoft\MIMEView`, written with RegCreateKeyEx and RegSetValueEx (value names WinPos, Columns, Sort1, ShowGridLines). A string scan of the binary finds that key and finds no `.cfg` name, which fits the VC6-era store from before the NirSoft move to a per-exe `.cfg`. The recreation keeps the registry store and the value names. Superseded 2026-11-22: when this was written the recreation used the same key, but commit 888668b moved it to `HKCU\Software\0xntpower\MIMEView`, so "the same registry key" no longer holds. See Deviations.

HRC v1.1 light touch. Added `[[nodiscard]]` to the two free functions whose result is load bearing, `EnumerateMimeTypes` and `FormatFromSwitch`. Nothing else changed. The code already honours the cheap rules (nullptr, initialized variables, enum class, static_cast in new code). The wide `(int)container.size()` narrowing casts were left as they are, to match the shared pattern across all tools and avoid churn, following HRC section 18.

Rebuild and re-validation. All four configs build clean (Debug and Release, Win32 and x64) under VS 2022 v143. The rebuild launches without elevation. Geometry and the `/s` paths were not touched and keep their earlier validated behaviour. Corrected 2026-11-22: this paragraph said the toolbar empty area reads 255,255,255 and called that the original's look. Measured side by side on the hidden desktop with the config cleared, the original reads 240,240,240 and the rebuild read 255,255,255. Fixed in the pass below.

## Recreation credit (2026-11-18)

Commit 888668b replaced the nirsoft.net link in the HTML report credit line and moved the registry root to `HKCU\Software\0xntpower\MIMEView`. MIMEView's HTML reports carried no credit line then, so its HTML output did not change. (Corrected 2026-11-22: the original's HTML reports do carry one, linking `http://nirsoft.mirrorz.com/`, see the F3a section.) For MIMEView the registry root is the live settings store, not only the key a switch removes, see Deviations. The text, tab and tabular formats are unaffected.

## Review fix pass (2026-11-22)

What changed, by finding:

- F0c-2, toolbar colour. The original registers its class with `COLOR_BTNFACE + 1` (`sub_404ADA`) and leaves `WM_ERASEBKGND` to DefWindowProc, so the empty area of its transparent flat toolbar (`CreateToolbarEx`, style `0x50000900`) shows button face. WTL's frame answers `WM_ERASEBKGND` without painting, which left that area white. The frame now chains `rews::LightToolbarFrame`, whose erase handler fills the client area with button face. No v6 manifest is involved, so `PinToolbarLight` is not needed.
- A-M5. `EnumerateMimeTypes` returns `rews::ScanResult<MimeType>`. A failed open of `HKCR\MIME\Database\Content Type`, or an enumeration that stops on any status other than the end of the list, shows in the status bar after the item count. The `/s*` exports still write the rows that were read, an empty list when the open failed, as the original does.
- A-H1. The local `RegKey.h` copy is gone, the tool uses `src\common\RegKey.h` with `ExpandSz::Expand` and `DwordFrom::DwordOrBinary`, the two behaviours the copy had. Every `/s*` export is byte-identical before and after on this machine. The Choose Columns dialog stays local: it carries no column widths, which the shared template requires.
- 1A-L4. Copy goes through `rews::CopyTextToClipboard`.
- S-M7. The HTML report is made with `rews::CreateTempReport(L"mrp", L".html")`, link-safe, and written through the handle it returns. The name pattern is the one the recreation already used (`%TEMP%\mrpXXXX.tmp.html`).
- Q-M13. `WriteReport` creates the file with CreateFileW and writes it with `rews::WriteAll`, so a short write or a full disk is a failure.
- B-M3. The status text is built with `rews::FormatW`. Its text cannot reach the old 128-character buffer, so nothing changes.
- B-L5. The obsolete `InitCommonControls` call is gone, `InitCommonControlsEx` stays.
- B-L12, and a defect found with it. The Find dialog was created with an unchecked `Create`, and the frame never handled the registered `commdlg_FindReplace` message. WTL's find dialog deletes itself when it closes, so after the first close `m_pFind` pointed at freed memory and the next Find or the next message through `PreTranslateMessage` used it. The frame now keeps the object only when `Create` succeeds, clears the pointer on `FR_DIALOGTERM`, and searches the visible columns on `FR_FINDNEXT`, as the original does through `FindTextA` and `RegisterWindowMessageA("commdlg_FindReplace")`.
- Hardening on touched code. `ExtractTypeIcon` zero-fills its buffer and skips an icon whose `DefaultIcon` path fails to expand or does not fit, instead of passing an unterminated buffer on. The UTF-8 conversion in `Export.cpp` checks both calls.

Validation. Before and after, built Release Win32 and Release x64 into separate scratch roots and ran `/stext`, `/stab`, `/stabular`, `/shtml` and `/sverhtml` on this machine's HKCR (208 MIME types): all ten files are byte-identical. `tests\regress.ps1 -Tool MIMEView` passes against the original (`mimeview-stab`, Release Win32). `tests\gui\ui-loop.ps1` passes `mimeview` and the new `mimeview-toolbar` case on Win32 and x64: 640x480 at 0,0, showCmd 1, toolbar 240,240,240 on both sides in dark mode. `tests\MIMEViewTests` (72 checks) runs the registry walk against a synthetic HKCR put in place with `RegOverridePredefKey` (a 255-character type name, a REG_DWORD Extension, an empty value, an unterminated odd-length string, an expandable server path, binary EditFlags, a missing ProgID key, and an empty root that must report its error), pins the `/stab` line layout, feeds the shared hostile sentinels through both HTML layouts, and checks that every format reaches the file as the UTF-8 of `BuildReport` and that failed writes return false. Every configuration builds with no warning and `check-hardening.ps1` passes.

Not changed, found while comparing with the original: the `/stext`, `/stabular`, `/shtml` and `/sverhtml` layouts differ from the original's (for example `/stext` pads the titles to one width and starts with the separator line). Only `/stab` was ever claimed identical. Reported to the lead as a new finding rather than changed in this pass. (Closed by F3a, see below.)

## Export layouts (F3a, 2026-11-22)

The original's writer is `sub_403E9F`, one case per format, with the HTML framing in `sub_4041F4`, `sub_4055B9`, `sub_405626`, `sub_40567D` and `sub_4055FF`. It writes all nine columns in table order. Its engine shares the text and tabular primitives with the VNCPassView original (`%-18s: %s`, `%%-%d.%ds `) but not the HTML: MIMEView's reports colour each column along a gradient, wrap every cell in `<nobr>` closed by the misspelled `</norbr>`, and credit `http://nirsoft.mirrorz.com/`. So the VNCPassView layouts were not reused. Every layout was rebuilt from IDA and checked against the original's own files on this machine's HKCR (208 types):

- `/stext`: per item a rule of 50 `=`, then `%-18s: %s` per column, the rule again and an empty line.
- `/stabular`: no header line. Each cell is cut and padded to the width of the column table at `0x407290` (30, 10, 30, 20, 20, 100, 48, 7, 150) and followed by a space.
- `/shtml`: the head (`<html><head><title>`, ` <h3>`), the credit line, `<table border="1" cellpadding="5"><tr bgcolor="#E0E0E0">`, one `<th width="10%">` line per column (the width text is from the same table), then per item `<tr>` and per column `<td bgcolor=#RRGGBB><nobr>&nbsp;value</norbr> `, a CRLF, and `</table>` CRLF CRLF `</body></html>` at the end.
- `/sverhtml`: per item `<table border="1" cellpadding="5" width="80%">` and one line per column, `<tr><td bgcolor=#E0E0E0 width="30"><b><nobr>title</nobr></b><td bgcolor=#RRGGBB><nobr>value&nbsp;</norbr>`, then `</table><p>`. The template says `width="30%"` and the unknown `%"` conversion loses its percent sign, so the file reads `width="30"`.
- Colours: `sub_402DDA` interpolates each byte along three stops over eight steps in double and truncates, `sub_405509` prints them as `%2.2X%2.2X%2.2X`. The stops are E6E6FF, E6FFE6, FFE6E6 for `/shtml` and FFFFF0, FFF0F0, F0F0FF for `/sverhtml` (`0x4072FC`, `0x407308`).
- Escaping (`sub_40553A`): less-than, greater-than, double quote, ampersand, and the 0xB0 byte as the deg entity. Nothing else.
- Bytes: the original is an ANSI build. Each cell is narrowed to the ANSI code page before escaping and the file is written in that code page. The recreation wrote UTF-8 before. On this machine every value is ASCII, so the bytes did not change for that reason.

Evidence: the original, the build before this pass and the new Win32 Release build each wrote the five formats from a fresh folder through quietrun. Before, only `/stab` matched. After, `/stabular` is byte-identical, and every other differing line is one of the two recorded deviations: the 8 Office content types of 64 characters or more (F0c-1) and the credit link. `tests\MIMEViewTests\regress.cases.psd1` adds the four cases with rules for exactly those, and `regress.ps1 -Tool MIMEView` passes 5 of 5. `tests\MIMEViewTests` checks every format against two records the original wrote (`fixtures\`, the link swapped), the empty framing, the tabular cut, the escaping and the file bytes, in all six configurations. Debug and Release, Win32 and x64, build clean, hardening clean.

## Deviations

- Settings key (D-H1, recorded 2026-11-22). The original stores WinPos, Columns, Sort1 and ShowGridLines under `HKCU\Software\NirSoft\MIMEView`. The recreation stores Sort1, ShowGridLines and WinPos under `HKCU\Software\0xntpower\MIMEView` since commit 888668b, and `/noloadsettings` deletes that key. Kept by the lead rule on registry locations: the current key loses no settings. Settings saved by the original are not read.
- Content type length (F0c-1, recorded 2026-11-22). The original copies the type name into a 64-byte field (`sub_402A98(rec, name, 64)`), so names of 64 characters or more come out cut at 63. On this machine 8 Office types are cut that way. The recreation keeps the whole name, as the guide allows for a fixed-buffer truncation. The `mimeview-stab` regress case cuts the first column at 63 on both sides for that reason.
- Registry view on x64 (F0c-3, recorded 2026-11-22). The original is x86 only, so on 64-bit Windows it reads the 32-bit view of `HKCR\CLSID` and the ProgID keys. The x64 build reads the native 64-bit view, so its plugin name, file and version columns can differ from the original's and from the Win32 build's. That is the view a 64-bit tool should show, so it was kept. Comparisons with the original use the Win32 build.
- HTML report location. The original writes `mreport.html` beside its exe (`sub_403B76`, `sub_404767`) and opens it. The recreation writes a uniquely named file in `%TEMP%`, now created link-safe, because the exe folder is often not writable and a fixed name there can be planted.
- Scan errors (A-M5). The status bar adds the registry error after the item count where the original shows the count alone.
- Credit link (recorded 2026-11-22, F3a). The HTML credit line links `https://github.com/0xntpower/WinSysTools` where the original links `http://nirsoft.mirrorz.com/`, the repo convention the other NirSoft recreations follow.
