# VNCPassView: reverse-engineering notes

Target: `targets/vncpassview/VNCPassView.exe`, NirSoft VNCPassView v1.05, x86 PE, **ANSI/MultiByte**, VS2005-era (`c:\Projects\VS2005\VNCPassView\Release\VNCPassView.pdb`).
sha256 `816d7616238958dfe0bb811a063eb3102efd82eff14408f5cab4cb5258bfd019`, md5 `d28f0cfae377553fcb85918c29f4889b`. Image base 0x400000.
298 functions (IDA), 291 strings. Engines used: IDA idalib session `vncpassview`, cross-checked with rea to Ghidra 12.1.2 snapshot `analysis/snapshots/vncpassview.snap`.

Not packed. Uses the larger NirSoft shared framework (owner-generated column manager, language-file string loader `sub_40391D`, exception dialog, HTML/XML/CSV export engine) rather than the tiny MIMEView-era shell.

Elevation: the manifest has no `requestedExecutionLevel`, so both the original and the recreation run as the invoking user. The HKCU keys are always readable. The HKLM server keys are read with KEY_READ, and a server that restricts its key to administrators shows no row unless the tool is started elevated, in the original as in the recreation.

## Entry / startup
- `start` @0x408ae8, VS2005 CRT, then WinMain.
- The main window is a framework object. WM_CREATE is `sub_406185`. It builds menu 102, a status bar (`CreateStatusWindowA`, id 0x101), a toolbar of a separator and five buttons (`CreateToolbarEx`, id 0x102, bitmap 0x68, see the F3a section), and a `SysListView32` report list (id 0x103). Columns come from a descriptor table walked into the list through `sub_401BFB`.
- The password scan is a virtual method `sub_401911` (vtable slot 7 of the main class at 0x4094a0), which calls `sub_40867A(this+468)`.

## Core data model: the VNC sources
The scan `sub_40867A` reads a fixed set of server keys. For each it opens the key (`sub_40801F`, `RegOpenKeyExA` with samDesired 0x20019 = KEY_READ), reads the REG_BINARY **`Password`** value (`sub_4089B4`, capped under 255 bytes), and hands the ciphertext plus two codes to the decrypt-and-add routine `sub_4088EF`.

| # | Hive | Registry key | hive code | version code |
|---|------|--------------|-----------|--------------|
| 1 | HKCU | `SOFTWARE\RealVNC\WinVNC4`        | 2 Current User | 4 |
| 2 | HKLM | `SOFTWARE\RealVNC\WinVNC4`        | 1 System       | 4 |
| 3 | HKCU | `SOFTWARE\ORL\WinVNC3`            | 2 Current User | 3 |
| 4 | HKCU | `SOFTWARE\ORL\WinVNC3\Default`    | 2 Current User | 3 |
| 5 | HKLM | `SOFTWARE\ORL\WinVNC3`            | 1 System       | 3 |
| 6 | HKLM | `SOFTWARE\ORL\WinVNC3\Default`    | 1 System       | 3 |
| 7 | HKCU | `SOFTWARE\TightVNC\Server`        | 2 Current User | 0 |
| 8 | HKLM | `SOFTWARE\TightVNC\Server`        | 1 System       | 0 |

Then `sub_4087BF` handles **UltraVNC**: `sub_40806F` opens `HKLM\SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\Ultravnc2_is1` and reads `InstallLocation`. The install path plus `ultravnc.ini` is read with `GetPrivateProfileStringA(section "ultravnc", key "passwd")`. That value is a hex string, parsed to bytes by `sub_403382` (two hex chars per byte, spaces skipped), then decrypted the same way with hive code 1 System and version code 1.

## The fixed DES key and the decrypt routine
`sub_4088EF` writes the key one byte at a time onto the stack, then runs d3des over each 8-byte block of the stored blob:

| offset | byte |
|--------|------|
| 0 | 0x17 |
| 1 | 0x52 |
| 2 | 0x6B |
| 3 | 0x06 |
| 4 | 0x23 |
| 5 | 0x4E |
| 6 | 0x58 |
| 7 | 0x07 |

That is the fixed, well-known VNC obfuscation key (decimal 23, 82, 107, 6, 35, 78, 88, 7). It is never stored contiguously in the file, which is why a raw byte search misses it (it is built with eight immediate `mov` instructions). **rea to Ghidra independently confirms the same stack writes** (`local_11c=0x17 .. 0x52 .. 0x6b .. 0x23 .. 0x4e .. 0x58`, with the 0x06 and 0x07 bytes in the gaps).

- `sub_4020EB` is d3des `deskey`, pre-configured for **decryption**. Its round loop stores subkeys in reverse order (`v15=120, v16=124` decreasing). `sub_4021F6` is `cookey`.
- `sub_40229A` is the d3des `des` block function (scrunch, `sub_402315` = desfunc, unscrun).
- Per block it DES-decrypts the ciphertext under the fixed key and writes plaintext. The result is NUL-terminated at `len/8`. VNC passwords are capped at 8 characters by the servers, but the routine decrypts every whole block it is given.

VNC stores a password by DES-**encrypting** the plaintext with this key, so recovery is a straight DES-**decrypt**. The reconstruction implements a clean standard DES rather than transliterating the d3des tables.

**Key bit order (fixed 2026-11-22).** VNC's d3des reads each key byte least significant bit first, because its `bytebit` table is reversed against textbook DES. A textbook DES therefore needs the constant above with every byte bit-mirrored, `E8 4A D6 60 C4 72 1A E0`. The first recreation used the raw bytes and decoded every real blob to garbage. Its self-test only round-tripped through the same key, and the `/s` validation ran on a machine with no VNC installed, so neither caught it. `selfTest()` now also decrypts the published VNC ciphertext `D7 A5 14 D8 C5 56 AA DE` and expects `Secure!`.

Validation of the key fix: the same synthetic blob was written to `HKCU\Software\TightVNC\Server\Password` and both binaries were run with the save switches. The original and the rebuild both report `Secure!`, and `/stab` (24 bytes) and `/sxml` (195 bytes) are byte-identical. The test key was deleted afterwards. That run also showed that `/stext`, `/stabular`, `/shtml` and `/sverhtml` differed from the original. Those were fixed in the 2026-11-22 review pass below.

## Record struct (276 bytes, 0x114), built by `sub_4018A7`
The raw 264-byte struct from `sub_4088EF` is copied into a record object (vtable `off_40944C`):

| offset | field |
|--------|-------|
| +0x00  | vtable |
| +0x0C  | password string (decrypted, 256 bytes) |
| +0x10C | hive code (1 System, 2 Current User) |
| +0x110 | version code (0 TightVNC, 1 UltraVNC, 3 VNC3, 4 RealVNC4) |

## Columns: descriptor table at 0x40b990, getter at 0x401821
Display order is taken from the descriptor table (title ids 1001, 1003, 1002 in that order). The record getter `sub_401821` maps the display column index to the field:

| # | Title (STRINGTABLE) | source | value |
|---|---------------------|--------|-------|
| 0 | Password Type (1001) | hive code | module string 1100 + hive, so 1101 "System" or 1102 "Current User" |
| 1 | Version (1003)       | version code | `itoa(code)` base 10, and **blank when the code is 0** (TightVNC) |
| 2 | Password (1002)      | password | the decrypted string |

So Version shows "4" for RealVNC4, "3" for VNC3, "1" for UltraVNC, and nothing for TightVNC. This quirk is reproduced exactly.

## Config

**Superseded 2026-11-22.** The first version of this note said the config lived under `HKCU\Software\NirSoft\VNCPassView`. That string is in the binary but has no cross-references. The live store is `BasicProg.cfg`, see "Fidelity and HRC pass" below.

Values `WinPos` (WINDOWPLACEMENT), `Sort` (sort column), `Columns` (column-manager blob), `ShowGridLines`, `SaveFilterIndex`, `ShowInfoTip`. `/nosaveload` skips both load and save. `/deleteregkey` removes the dead registry key, which in the recreation is `HKCU\Software\0xntpower\VNCPassView` (see "Recreation credit").

## Commands (menu 102 / context 104 / accel 103)
Save(40001) Exit(40002) About(40003) Refresh(40004, F5) ShowGridLines(40005) HtmlReportAll(40006) SelectAll(40007, Ctrl+A) Copy(40008, Ctrl+C) Properties(40009, Alt+Enter) HtmlReportSelected(40010) ChooseColumns(40011) AutoSizeColumns(40012, Ctrl+Plus) Find(40014, Ctrl+F) DeselectAll(40015, Ctrl+D). Toolbar buttons Save/Refresh/Copy/Properties/Exit.

## Export / CLI
Formats (STRINGTABLE 501-506): Txt, Tab delimited, Tabular, HTML Horizontal, HTML Vertical, XML. Report title "VNC Passwords" (string 8). Save title "Select a filename to save" (string 7).

Switches of the original: `/stext /stab /stabular /shtml /sverhtml /sxml <file>` (matched without regard to case, `/STAB` saves too), `/nosaveload`, `/deleteregkey`, `/savelangfile`. The recreation adds `/selftest` and does not parse `/savelangfile`, see Deviations.

Layouts, taken from the original run on two seeded synthetic values (2026-11-22). The original is ANSI and writes the bytes of the ANSI code page with no BOM.

- `/stext`: per item a line of 50 `=`, then `%-18s: %s` per column, then the `=` line again and a blank line.
- `/stab`: each value followed by a tab, then CRLF.
- `/stabular`: no header line. Each value is cut to 30 characters and padded to 30, followed by one space.
- `/shtml`: HTML 3.2, `<!DOCTYPE ...>`, `<title>`, a `" <h3>VNC Passwords</h3>"` line with a leading space, the `Created by using` credit line, then `<table border="1" cellpadding="5"><tr bgcolor="E0E0E0">` on the same line, one `<th>Title` line per column, one `<tr>` line per item with `<td bgcolor=#FFFFFF nowrap>` cells, `</table>`, a blank line and `</body></html>` with no final CRLF. The th, tr and td elements are never closed.
- `/sverhtml`: the same head, then per item `<table border="1" cellpadding="5">`, one `<tr><td bgcolor="E0E0E0" nowrap><b>Title</b><td bgcolor=#FFFFFF nowrap>value` line per column and `</table><p>`, then a blank line and `</body></html>`.
- Both HTML formats escape `&`, `<`, `>` and `"`, keep `'`, and write `&nbsp;` for an empty value.
- `/sxml`: declaration `<?xml version="1.0"  encoding="ISO-8859-1" ?>` (note the double space), root element `vnc_passwords`, per-item `<item>` and lowercased underscore tags, the same four escapes.

## Deviations

- Unicode (WTL) rather than the original ANSI build. Since 2026-11-22 each decrypted password is read in the ANSI code page and every export is written in it, so the saved bytes match the original for every password, not only ASCII ones.
- The `Columns` config blob uses a small private layout rather than the original framework blob (only the value name is preserved).
- `/savelangfile` is not parsed. Language files are not reconstructed, so that switch opens the GUI instead of writing a language file.
- `/selftest` is added by the recreation. It runs the DES self-check (FIPS vector, VNC round trip, the published `Secure!` ciphertext) and exits 0 on a pass, with no UI.
- Full record fidelity is kept where the original uses fixed buffers.
- Deliberate deviation (2026-11-22): the HTML credit line links to `https://github.com/0xntpower/WinSysTools` instead of `http://www.nirsoft.net/`, as in every recreation (see "Recreation credit"). Everything else in both HTML reports is byte-identical.
- Deliberate deviation (2026-11-22, S-L10): `/sxml` drops C0 control characters other than tab, CR and LF. The original writes them raw, which makes the file unreadable to any XML parser. A password holding such a byte is the only input where the bytes differ.
- Deliberate deviation (2026-11-22, S-M20): the HTML report opened by View > HTML Report is created link-safe in `%TEMP%` (`vncXXXX.tmp.html`) and deleted when the tool exits. The original leaves it behind.
- Deliberate deviation (2026-11-22, S-L34): Copy marks the clipboard data so Windows keeps it out of clipboard history and cloud clipboard. The copied text is unchanged.
- Deliberate deviation (2026-11-22, A-H1): Column Settings is the shared dialog (`src\common\ColumnsDlg.h`). Pressing OK with every column unchecked now keeps the previous columns, where the old local copy showed only Password Type. The original's behaviour for that case was not checked.
- Open, found 2026-11-22: the original's toolbar has six buttons (five and one separator, last button ending at x 123) where the recreation has five (ending at x 115). The empty area reads 240,240,240 on both. Not changed in this pass. (Closed by F3a, see below.)

## Status
Data and presentation fully recovered and reconstructed as clean C++20 + WTL under `src/VNCPassView/`, reusing the extracted resources (`res/VNCPassView.rc`). The project defines Debug and Release for Win32 only, like the x86 original.

**Superseded 2026-11-22.** The validation below rested on empty output: this box has no VNC data, so `/stext` and `/stab` were empty on both sides and `/sxml` compared 82 bytes of framing. It proved nothing about rows, and it missed the wrong DES key and four differing formats. The GUI line referred to a screenshot that is no longer kept. The measured values and the populated comparison are in the 2026-11-22 pass below.

- Crypto self-check: `/selftest` runs the DES core against the FIPS known-answer vector (key 0x133457799BBCDFF1, plaintext 0x0123456789ABCDEF, cipher 0x85E813540F0AB405) and a VNC round trip with the fixed key. Exit code 0 (pass) in both Debug and Release.
- `/s` parity (empty output only, see above).
- GUI: the rebuild launches without crashing, with the title, menus, the 5-button toolbar, the three columns in the recovered order, grid lines and the "0 item(s)" status bar. Debug and Release built, Win32.

## Fidelity and HRC pass

Config storage (changed). Re-reading the original settled where it persists. The config routine `sub_4067A2` builds a path from the module directory and appends the hardcoded name **`BasicProg.cfg`** (a leftover from the NirSoft project skeleton, not `VNCPassView.cfg`), opens it as an INI with section **`[General]`**, and reads or writes the values `ShowGridLines`, `SaveFilterIndex`, `ShowInfoTip`, `WinPos`, `Columns`, and `Sort`. Binary values run through `sub_403307`, which formats each byte with `"%2.2X "`, so the stored form is uppercase space-separated hex with no trailing space. The registry string `Software\NirSoft\VNCPassView` is still in the binary but has zero cross-references, so it is dead.

The recreation had been using that dead registry key for its config. It now writes `BasicProg.cfg` next to the exe, section `[General]`, with the same value names and the same hex encoding. The legacy registry constant is kept only for the `/deleteregkey` switch, matching the vestigial key in the original.

HRC v1.1 light touch. The new config helpers use static_cast, nullptr, and initialized locals. Added `[[nodiscard]]` to `FormatFromSwitch`, `EnumerateVncPasswords`, `des::vncDecrypt`, and `des::selfTest`, whose results are load bearing. No reformatting and no cast sweep, following HRC section 18.

Rebuild and re-validation. **Superseded 2026-11-22** where it says four configurations (the project defines Win32 only) and where it calls the empty `/s` run byte-identical. A config round-trip against the original, both run in isolated folders and closed cleanly, confirms both write `BasicProg.cfg` with section `[General]`, matching value names, and a byte-for-byte matching `WinPos` encoding. The toolbar empty area reads 240,240,240 and the default geometry of 400 by 200 matches.

## Recreation credit (2026-11-18)

Commit 888668b replaced the nirsoft.net link in the HTML report credit line and moved the registry root to `HKCU\Software\0xntpower\<Tool>`. HTML rows in the validation tables above predate that commit and no longer match byte for byte. The text, tab, tabular, comma and XML formats are unaffected. For VNCPassView the registry root is the dead `/deleteregkey` key only, the settings live in `BasicProg.cfg`.

## Review fix pass (2026-11-22)

Rows from `.full-review\fix-index.md` (G4).

Exports (fidelity restored). `/stext` gained the opening `=` line per item, `/stabular` became the original's headerless 30-character layout, and `/shtml` and `/sverhtml` became the original's HTML 3.2 report. The layouts are listed under "Export / CLI". Save switches are matched without regard to case, as in the original.

ANSI bytes (fidelity restored). A decrypted byte of 0x80 or more was widened with sign extension (E9 became U+FFE9) and the report was written as UTF-8, so such a password saved as three wrong bytes. The password is now read in the ANSI code page and every report is written in it, narrowed before escaping (S-M16), which is what the ANSI original does.

Shared units. `rews::RegKey` with `ExpandSz::Keep` replaces the local `RegKey.h` (deleted), `LightToolbarFrame` carries the erase handler, `CColumnsDlgT` replaces the local Column Settings class, `CopyTextToClipboard` with `Privacy::Secret` replaces the local copy routine, `CreateTempReport` and `TempReportList` make and delete the HTML report, `FormatW` replaces every `wsprintfW`, `FlushOk` checks the save. The Find dialog is created through a `unique_ptr` and released to its window only when `Create` succeeds (B-L12). The obsolete `InitCommonControls` call is gone (B-L5). The decrypt routine wipes its block buffer and the decoded password copy, and reserves its output so no freed copy is left (S-L38).

Validation, all on this box with no VNC data installed (every location under `RequireAbsent` checked absent first):

- Original against rebuild on two seeded synthetic values in HKCU (the published `Secure!` blob under TightVNC and a 48-byte blob made with .NET DES under ORL WinVNC3, whose plaintext holds `<b>&"q'`, an E9 byte and a 01 byte). Before the pass `/stab` and `/sxml` matched and `/stext`, `/stabular`, `/shtml`, `/sverhtml` differed, and the E9 byte came out as EF BF A9 in every format. After it, `/stext` (417 bytes), `/stab` (83), `/stabular` (190) are byte-identical, `/shtml` and `/sverhtml` are byte-identical except the credit URL, and `/sxml` differs only by the dropped 01 byte. `tests\VNCPassViewTests\regress.cases.psd1` holds these cases, an uppercase `/STAB` case and the empty HTML framing, 10 of 10 pass with the shared cases.
- `tests\VNCPassViewTests`: the DES core against FIPS and 2,000 CNG blocks, the decoder against the published vector, the UltraVNC hex path, 500 CNG-encrypted random passwords, every blob length from 0 to 64 on a guarded buffer, the six formats against the bytes the original wrote, and the hostile sentinel set through both HTML formats and the XML (strict parse, no raw markup, the fullwidth sentinel under cp1252). 121 checks, all configurations including Asan.
- Window with the config cleared, measured on the hidden desktop: original and rebuild both at 0,0 with 400 by 200, toolbar empty area 240,240,240 on a dark-mode system.
- Build: Debug and Release Win32, no warnings, hardening check clean, `/selftest` exits 0 in both.

## Toolbar (F3a, 2026-11-22)

`sub_406185` passes `CreateToolbarEx` six TBBUTTON records over bitmap 0x68: a separator first, then Save (40001, image 1), Refresh (40004, image 5), Copy (40008, image 2), Properties (40009, image 3) and Exit (40002, image 4). The strip's image 0 is a find glyph the tool never uses. The recreation had five buttons with images 0 to 4, so Save showed the find glyph and Refresh the floppy disk. It now builds the same six records (`CreateToolbar` in `MainFrame.h`).

Evidence, on the hidden desktop with no VNC data on the box: uiprobe gives 6 buttons with the last ending at x 123 for both (the rebuild had 5 ending at x 115 before), empty area 240,240,240. A capture of the top strip shows the same glyphs in the same places. Proven against the original, no deviation entry.

Still different, not changed: the original greys Save, Copy and Properties (menu and toolbar) while nothing is selected, and HTML Report while the list is empty (`sub_405E00`). The recreation keeps them enabled, as the other NirSoft recreations do. A menu dump of both windows differs only in those enable states.

Validation: Debug and Release Win32 build clean, hardening clean, `VNCPassViewTests` 6 of 6, `regress.ps1 -Tool VNCPassView` 10 of 10.
