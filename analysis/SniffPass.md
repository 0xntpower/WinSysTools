# SniffPass -- reverse-engineering notes

Target: `targets/sniffpass-x64/SniffPass.exe` -- NirSoft SniffPass v1.13, x64 PE, ANSI
(MultiByte, VC2005 era). sha256 `c92580318be4effdb37aa67145748826f6a9e285bc2426410dc280e61e3c7620`,
md5 `b68e5f362582d15b2c904133f80bdfa6`. Image base 0x140000000. 317 functions, 351
strings. requireAdministrator manifest with comctl32 v6. Engine used: IDA idalib MCP
session `sniffpass`.

## Entry / startup
- `start` @0x140010CB0 is the VC CRT stub, then `WinMain` @0x14000C70C.
- `WinMain`:
  - LoadLibrary comctl32.dll and call InitCommonControlsEx, on failure MessageBox
    "Error: Cannot load the common control classes." and return 1.
  - LoadLibrary shell32.dll and resolve SHGetSpecialFolderPathA dynamically.
  - CoInitialize, WSAStartup(2).
  - Parse the command line into an arg list.
  - If `/nocapdriver` is absent, call the WinPcap loader `sub_140010A10`.
  - If `/savelangfile` is present, write the language file and return.
  - If `/deleteregkey` is present, RegDeleteKeyA `HKCU\Software\NirSoft\SniffPass` and return.
  - CreateWindowExA with class "SniffPass", title "SniffPass", style 0xCF0000
    (WS_OVERLAPPEDWINDOW), X=0 Y=0 width=640 height=480.
  - Message loop with TranslateAcceleratorA and IsDialogMessageA.

## Capture backend (the key finding)
SniffPass has four capture methods, chosen in the Capture Options dialog (resource 108)
and stored as `CaptureMethod` in the cfg:

| CaptureMethod | Method | How it is reached |
|---------------|--------|-------------------|
| 0 | Raw Sockets (Windows 2000/XP) | WS2_32 statically linked, window class `PacketSnifferClass1`, `WSAIoctl` with SIO_RCVALL on a raw socket, no driver needed |
| 1 | WinPcap Packet Capture Driver | `wpcap.dll` loaded dynamically |
| 2 | Network Monitor Driver | `npptools.dll` loaded dynamically |
| 3 | Network Monitor Driver 3.x | `NmApi.dll` loaded dynamically |

There is no static import of `wpcap.dll`, `NmApi.dll` or `npptools.dll`. Each driver
backend is loaded with LoadLibraryA and resolved with GetProcAddress. `sub_140010A10`
loads `wpcap.dll` and resolves the full set of pcap entry points (pcap_findalldevs_ex,
pcap_freealldevs, pcap_open, pcap_close, pcap_next_ex, pcap_loop, pcap_compile,
pcap_setfilter, pcap_freecode, pcap_next, pcap_findalldevs, pcap_open_live,
pcap_open_offline, pcap_dispatch). If the library fails to load or any entry point is
missing, it frees the module and reports the backend unavailable. The BPF filter string
is `ip proto \tcp or \udp or \icmp`. Adapter enumeration uses `GetAdaptersInfo` from
`iphlpapi.dll`, loaded dynamically, plus the registry key
`Software\Microsoft\Windows NT\CurrentVersion\NetworkCards`.

The recreation reproduces this dynamic loading in `Capture.cpp`. The pcap, NmApi and
npptools function names are declared inline, so the project builds and launches with no
capture SDK and no driver installed. When a driver method is selected and its DLL is
absent, the probe reports the backend missing and the tool shows the original's failure
text (STRINGTABLE 9) rather than crashing.

### No live capture in the recreation (security)
This tool handles credentials, so the recreation performs no live capture at all. No
socket is put into receive mode and no packet is ever read. The only credential parsing
that runs is the self test against synthetic vectors. Start Capture probes the selected
backend and either reports the driver missing or states that live capture is disabled by
design. Import From Capture File is also declined, because a user supplied capture file
could hold real traffic. No real credential is captured, logged, shown or transmitted.

## Credential parser (`sub_14000DCF0`)
The parser runs over one reassembled TCP connection, modelled as an ordered list of
segments (each segment is one captured packet payload). Each segment is split into CRLF
lines, and the protocol state machines key off the segment index, the same way the
original keys off the packet index. Helper functions confirmed by decompilation:

- `sub_140004DFC` case insensitive substring search, returns index or -1.
- `sub_14000DBB8` space tokenizer, drops empty tokens.
- `sub_140001CA8` base64 decode, standard table (A-Z a-z 0-9 + /), stops at the first pad.
- `sub_140004F98` bounded string copy.
- `sub_14000E810` emit a record with the local and remote endpoints swapped.

Detection rules, per protocol:

- POP3: a line beginning `USER ` captures the user. The server reply in the next segment
  beginning `+` marks POP3. A line beginning `PASS ` captures the password and emits.
- FTP: same USER and PASS flow, but the server reply in the next segment beginning with a
  digit (for example `331`) marks FTP.
- IMAP: a line with `login ` not at the start, tokenized to four tokens with the second
  equal to `login`, is `<tag> LOGIN <user> <pass>`. The record emits when a later line
  begins with the stored tag.
- SMTP: a line `AUTH LOGIN` opens the state and records its segment index. The two `334 `
  server prompts are counted, the base64 username arrives two segments after AUTH, the
  base64 password four segments after, and the record emits once both prompts are seen.
- HTTP basic: a first line beginning `get ` marks the connection, then a later line
  beginning `authorization` whose second to last token is `basic` has its last token
  base64 decoded and split on `:` into user and password.

Protocol codes match STRINGTABLE 1100..1105: 0 Unknown, 1 SMTP, 2 POP3, 3 IMAP, 4 FTP,
5 HTTP.

## Columns (STRINGTABLE 1001..1009)
Nine columns, array index is the field index. Default widths from the cfg Columns blob.

| # | Title | default width |
|---|-------|---------------|
| 0 | Index | 60 |
| 1 | Protocol | 60 |
| 2 | Local Address | 100 |
| 3 | Remote Address | 100 |
| 4 | Local Port | 80 |
| 5 | Remote Port | 80 |
| 6 | User | 80 |
| 7 | Password | 80 |
| 8 | Capture Time | 130 |

## UI
- Main window: a single owner-data SysListView32 (LVS_OWNERDATA, id 0x103), toolbar
  (CreateToolbarEx, strip bitmap 104, id 0x102) and status bar (id 0x101). Menu 102.
- Toolbar strip 104 holds seven images. Image order, recovered from the TBBUTTON array in
  `sub_1400098D0`: 0 Find, 1 Save, 2 Copy, 3 Properties, 4 Exit, 5 Start Capture, 6 Stop
  Capture. Button order: Start, Stop, separator, Save, Copy, Properties, Find, separator,
  Exit.
- Dialogs: Capture Options (108), Properties (105), Column Settings (1096), About (112),
  Exception (107).
- Status text: "%d item(s)" plus ", %d Selected" when there is a selection.

## Config -- SniffPass.cfg, section [General]
File based since version 1.03, read with GetPrivateProfileIntA and
GetPrivateProfileStringA. Keys: ShowGridLines, SaveFilterIndex, ExcludeDuplicates,
BeepOnNewPassword, AddExportHeaderLine, AddToWindowsFirewall, CaptureMethod,
PCapAdapterName, AdapterName, NetMonAdapterName, NetMon3AdapterName, plus the WinPos and
Columns hex blobs and the Sort integer. The original's `/deleteregkey` removes the legacy
key `HKCU\Software\NirSoft\SniffPass`. The recreation's removes
`HKCU\Software\0xntpower\SniffPass` (see Recreation credit).

## Export
Seven formats, filter and order from STRINGTABLE 501..507: Text, Tab delimited, Tabular,
HTML Horizontal, HTML Vertical, XML, Comma delimited. Report title "Sniffed Passwords"
(STRINGTABLE 8). The HTML follows the HTML 3.2 template with the "Created by using"
line, whose link now points at this repository instead of nirsoft.net (see Recreation
credit), and the XML declares ISO-8859-1. Output is single byte ANSI with no byte
order mark, matching the ANSI build. The Tab and Comma formats carry a header line only
when Add Header Line is on.

## Command line switches
Present in this binary: `/noloadsettings`, `/noreg`, `/nocapdriver`, `/savelangfile`,
`/deleteregkey`. The recreation parses all of them except `/nocapdriver`, which has
nothing to skip because the recreation loads no capture driver at startup. This x64 v1.13 binary carries no `/stext` style save-and-quit switches.
The export engine is reached through File > Save in the original. The recreation keeps the
original switches and adds the standard NirSoft `/s*` headless export plus a `/selftest`
mode, both for offline validation. The `/s*` and `/selftest` paths are the recreation's
own, noted here so the difference from the binary is on the record.

## Validation

### Per-protocol parser self check (synthetic vectors, `/selftest`)
Each vector is a hand built byte stream with invented values. Run on the Release binary:

```
POP3: PASS
FTP: PASS
IMAP: PASS
SMTP: PASS
HTTP: PASS
parser: ALL PASS
```

Vectors used:
- POP3 `USER alice` / `+OK` / `PASS wonderland` -> POP3, alice, wonderland
- FTP `USER bob` / `331 Password required` / `PASS buildr` -> FTP, bob, buildr
- IMAP `a1 LOGIN carol p@ssw0rd` / `a1 OK LOGIN completed` -> IMAP, carol, p@ssw0rd
- SMTP `AUTH LOGIN` / `334 VXNlcm5hbWU6` / `ZGVtbw==` / `334 UGFzc3dvcmQ6` / `czNjcjN0`
  -> SMTP, demo, s3cr3t
- HTTP `GET ... Authorization: Basic d2VidXNlcjp3M2JwNHNz` -> HTTP, webuser, w3bp4ss

### Build
Clean build with VS 2022 v143, Debug x64 and Release x64, both 0 errors. The only Release
warnings are D9025 "/Ob2 overridden with /Ob3", emitted for every tool by the shared
`Directory.Build.targets`. The Release binary is x64, 454656 bytes, static CRT, with the
requireAdministrator manifest embedded from the extracted `res\SniffPass.rc`.

### Export format match (framing only)
`/selftest <dir>` writes the seven formats from synthetic rows. This compares the framing
with the binary's own template strings, not populated output: the original has no `/s*`
switch and captures live, so no populated export of the original was ever compared.
Checked against the binary's own template strings: HTML 3.2 DOCTYPE, `<table border="1" cellpadding="5">`,
header row `bgcolor="E0E0E0"`, data cells `<td bgcolor=#FFFFFF nowrap>`, the "Created by
using" anchor (now the repository link), the vertical layout `<tr><td nowrap><b>%s</b>`, the XML header
`<?xml version="1.0"  encoding="ISO-8859-1" ?>` with lowercased tag names joined by `_`, the text
layout `%-18s: %s` with `=` separators, and tab and comma header lines. All match. Files
are single byte ANSI with no byte order mark.

### Launch geometry match
Rebuild first launch window rect is L=0 T=0 R=640 B=480, size 640x480, matching the
original CreateWindowExA(X=0, Y=0, width=640, height=480, WS_OVERLAPPEDWINDOW).

### Light toolbar
The rebuild carries the comctl32 v6 manifest, so the three edit toolbar fix is applied:
PinToLightMode before InitCommonControls, PinToolbarLight after the toolbar is made, and
the WM_ERASEBKGND handler returning FillFrameBtnFace. The ToolbarWindow32 child of the
elevated rebuild was captured and its empty area reads 240,240,240 at x = 560, 600, 610
and 620. That pixel read is the evidence. The cropped screenshot this line used to name
was never committed.

## Anything that did not match
- The original x64 v1.13 binary has no `/s*` save-and-quit switches. The recreation adds
  them for offline validation. Noted above.
- The recreation performs no live capture, so no rows are produced at run time. This is a
  deliberate security choice, not a fidelity gap in the parser, which is validated against
  synthetic vectors.
- Import From Capture File is declined in the recreation for the same security reason.
- The original uses fixed 129 byte user and password buffers in the parser. The recreation
  uses std::string, keeping full data fidelity, a deliberate improvement over the original
  truncation.

## Runtime validation

Date 2026-11-17. Framing only: the parser was fed one loopback exchange through a probe,
and no populated export of the original was compared. Npcap is installed, but this build performs no live capture by design (see
"No live capture in the recreation"). SECURITY-CRITICAL tool, so the credential path was
driven with a real loopback exchange fed into the tool's own parser, using only invented
values. No real login, mail server or account was involved.

### Live loopback exchange, invented credentials
A throwaway in-process server bound `127.0.0.1` on an ephemeral port. A client connected over
loopback and ran an unencrypted POP3 USER/PASS exchange. The three application payloads that
crossed the loopback socket, in wire order:

```
seg0 (client to server): USER testuser\r\n
seg1 (server to client): +OK testuser welcome, send PASS\r\n
seg2 (client to server): PASS fakePassword123\r\n
```

Every value here was invented for this run.

### The real parser recovered the pair
Those three captured payloads were fed into the tool's own `ParseConnection`
(`CredParser.cpp`, compiled unchanged into a probe). It returned exactly one credential:

```
credentials recovered  : 1
  protocol=POP3 user=[testuser] pass=[fakePassword123]
```

So the behavioural core of SniffPass reassembles the loopback POP3 flow and recovers the
username and password that were sent, keyed off the segment order the same way a live capture
would feed it.

### Shipped-binary self-check and GUI launch
`SniffPass.exe /selftest` on the Release binary, run elevated, passed every protocol: POP3,
FTP, IMAP, SMTP and HTTP all PASS, with "parser: ALL PASS", and it wrote the seven export
formats. The Release GUI launched elevated, created its window (class `SniffPass`, 640 by
480), stayed responsive and did not crash. A cropped top strip (toolbar only, empty list, no
credential shown) confirmed the light toolbar band with colour icons.

### Not validated
The recreation does not open a socket in receive mode and declines capture files, so the
parser was reached through the loopback bridge above rather than through Npcap. That is the
deliberate security boundary, not a parser gap. No real authentication traffic was touched.

## Fidelity and HRC pass

Date 2026-11-17. A config-storage fidelity review against the original plus a light
HRC v1.1 touch on the one file changed. No behaviour change beyond the config byte
format.

### Config storage, one fix
The shipped SniffPass.cfg in targets is ground truth. It confirms section [General] and
every value name already matched. The gap was the binary value encoding. The shared
NirSoft config layer writes WinPos and Columns as uppercase hex byte pairs joined by a
single space with no trailing space, for example "2C 00 00 00". The recreation wrote the
same bytes as one unspaced run, so it could neither read the shipped cfg's WinPos and
Columns nor produce a cfg the original could read.

Fixed in Config.h. toHex now joins the pairs with a single space and no trailing space,
and fromHex skips the separators, so it still reads any older unspaced value too. The
Columns record stays width (LE WORD) then internal index (LE WORD), and Sort stays a
signed decimal, both already correct.

### HRC edits
In the same Config.h the C-style casts in the profile getters and the column packing
became static_cast, and toHex and fromHex gained [[nodiscard]]. The unscoped enums
CaptureMethod, ColKind and Protocol were left as is. Each is used across several files and
some values are stored or compared as integers, so an enum class switch would ripple and
risk a behaviour change, which the surgical rule rules out.

### Rebuild and re-validation
- Debug and Release x64 rebuilt clean with VS 2022 v143, only the usual /Ob2 to /Ob3
  override warning.
- Config interop over the tool's own Config.h. Loading the shipped SniffPass.cfg recovers
  the placement, CaptureMethod 1, the adapter GUID and all nine columns with their widths,
  and re-saving emits WinPos and Columns byte-for-byte identical to the shipped file. PASS.
- Parser self-check on the Release binary, run elevated. POP3, FTP, IMAP, SMTP and HTTP
  all PASS, with parser ALL PASS, and the seven export formats were written.
- Export formats stay intact. The XML declares ISO-8859-1, the HTML carries the HTML 3.2
  DOCTYPE, and the comma format is single-byte ANSI with no byte order mark.
- First-launch geometry 640 by 480, matching the original.
- Light toolbar. The elevated rebuild's ToolbarWindow32 empty area reads 240,240,240 at
  four points and the cropped strip shows the colour icons on a light band.

## Runtime DLL search restricted (2026-11-22)

Reworded 2026-11-22 (D-M12): the evidence line at the end of this section comes from a
standalone probe that loads `VssApi.dll`, not from SniffPass itself. SniffPass's own
loads are covered by `tests\SniffPassTests` since the review fix pass below.

The entry point now calls `HardenDllSearch()` from `common/DllSearch.h` first, which sets `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS)`. A runtime `LoadLibrary` by bare name (`wpcap.dll`, `npptools.dll`, `NmApi.dll`, `iphlpapi.dll`) no longer searches the exe folder, the current directory or PATH, so a DLL planted beside the elevated tool is not loaded. `/DEPENDENTLOADFLAG` only ever covered the static imports. No visible change on a normal system. Checked with a probe: a bare-name `VssApi.dll` load picks a planted copy beside the exe without the policy and the System32 copy with it. Corrected 2026-11-22: "no visible change" did not hold for Network Monitor 3.x, see the next section.

## Recreation credit (2026-11-18)

Commit 888668b replaced the nirsoft.net link in the HTML report credit line and moved the registry root to `HKCU\Software\0xntpower\SniffPass`. HTML rows in the validation tables above predate that commit and no longer match byte for byte. The text, tab, tabular, comma and XML formats are unaffected. For SniffPass the registry key is only what `/deleteregkey` removes, the settings live in `SniffPass.cfg`.

## Review fix pass (2026-11-22)

Evidence came from the original in IDA (idalib, scratch copy) and Ghidra 12.1.2 through rea: `sub_14000DCF0` (parser), `sub_140001CA8` and `sub_140001C6C` (Base64), `sub_14000DBB8` (space split), `sub_140004DFC` (case-insensitive find), `sub_140004F98` (bounded copy), `sub_14000AC4C` and `sub_140004CE0` (save and its error box), `sub_1400098D0` and `sub_1400051C4` (report path).

Parser and Base64 brought in line with the original (T-M4). The recreation's model departed from the decompiled code in these places, each now pinned by a test:
- Base64. The original reads its input as a C string, decodes nothing under three characters, decodes a group while at least three characters remain (a short last group reads the terminator as 0), and stops after one or two bytes at a `=` in the third or fourth place. `Zm` gave 3 bytes and now gives none, `Zm9v\r\nYmFy` gave 9 and now gives 6. The other non-canonical inputs already matched.
- An empty `PASS ` line no longer closes a POP3 or FTP record with an empty password. The original copies the value and emits only when both values are non-empty.
- An IMAP LOGIN whose tag is empty matches the next line, because the original compares `strlen(tag)` characters.
- The IMAP token split is now a literal port: the end of the line closes an open quote (`strchr("\"", c)` also matches the terminator), and leading spaces inside quotes are dropped by the original's counting loop, which stops early on a long run.
- Decoded HTTP and SMTP values end at the first NUL, as the original's C strings do, so a colon after a decoded NUL is not seen.
- A `+` reply right after the username marks POP3 and skips the SMTP check for that line, as in the original.

Other changes:
- I-1. `EnumerateAdapters` uses the real `IP_ADAPTER_INFO` from `<iphlpapi.h>`. The packed private copy had the right offsets only up to `Description`, which was all it read. `GetAdaptersInfo` is still resolved at run time.
- D-M12, Network Monitor 3.x. A probe in `tests\SniffPassTests` puts a stand-in `NmApi.dll` in a folder on PATH: the default search finds it, the hardened search does not. Network Monitor 3.x installs `NmApi.dll` in `%ProgramFiles%\Microsoft Network Monitor 3`, which the original reached through PATH, so after `HardenDllSearch()` that backend was reported missing. The probe now tries the bare name first and then that folder by full path, with `LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32`. Program Files is admin-owned. Not checked against a real Network Monitor 3.4 install, none is on this machine. A copy installed elsewhere is still not found. The comment in `Capture.cpp` now says what the hardened search covers.
- T-H3. The same test project plants `wpcap.dll` and `Packet.dll` (copies of `version.dll`) beside a copy of the test exe and in its current folder, then runs the WinPcap probe: unhardened it takes the plant and fails, hardened it takes System32's Npcap copy and resolves every entry point. A `dll-plant.ps1` run of the shipped binary would pass without testing anything, because no command-line path of SniffPass loads `wpcap.dll`.
- T-M9 and a config fix. The `.cfg` the original wrote (`tests\fixtures\cfg\SniffPass_original.cfg`, the adapter id replaced by an invented one of the same length) loads with the right values and saves to a new file byte for byte. That needed one fix: the recreation wrote Sort, Columns, WinPos in that order and the original writes WinPos, Columns, Sort, so a new `.cfg` came out in a different order. An existing `.cfg` was already updated in place.
- Q-M13 and the save error. `WriteReport` creates the file with CreateFileW and writes through `rews::WriteAll`. A failed save now shows the original's box: `Error %d: %s`, caption `Error`, MB_ICONWARNING (`sub_14000AC4C`, `sub_140004CE0`). The recreation had been silent.
- S-M7 and S-M20. The HTML report comes from `rews::CreateTempReport(L"spw", L".html")`, link-safe, and is deleted when the tool exits.
- S-L34 and 1A-L4. Copy goes through `rews::CopyTextToClipboard` with `Privacy::Secret`, so copied passwords stay out of clipboard history and cloud sync.
- XML (S-L10, lead decision). C0 controls other than tab, CR and LF are dropped from XML cells, so the file is well-formed. HTML keeps them as the original does.
- Shared units: `narrow`, `htmlEscape` and `csvField` are now thin calls into `common\Escape.h` (same bytes, the narrowing still comes first), the toolbar erase handler is `rews::LightToolbarFrame`, B-L12 the find dialog is handed over only after `Create` succeeds. `Config.h` and the Column Settings dialog stay local (A-H1 asks to move them when touched, and the only `Config.h` change was the write order).
- `/selftest` now fails when an export cannot be written, and the recreation-only `/s*` path exits 1 on a failed write.
- 2B.S-M2 does not apply to SniffPass: its display cells are built once in `MakeRecord`, `column()` returns a reference, and the comparator only runs `_wcsicmp` on stored strings. Nothing is formatted per comparison, so the sort was left as it is.

Validation:
- `tests\SniffPassTests`, 101 checks in Debug and Release x64, Asan x64 (the plant case is skipped there because a copied exe cannot find the ASan runtime) and the Analyze build: RFC 4648 vectors, 2,000 random encodings against CryptStringToBinaryA, the eight non-canonical inputs as the original's bytes, the five shipped vectors, eleven negative and quirk vectors, fourteen hostile connections and 20,000 random fragment connections, the shared hostile sentinels in all seven formats (HTML and XML free of raw markup, XML parses with IXmlReader under DTD prohibition), the config round trip, the NmApi search and the WinPcap plant.
- The shipped `/selftest` of the Release x64 build before and after this pass, run elevated through the launcher (one console flash, logged at 16:54:52): parser ALL PASS on both, and all seven export files plus the report are byte-identical.
- No regress case: the original needs elevation and has no `/s*` switch, and `regress.ps1` has no elevated lane.

## Deviations

Recorded 2026-11-22. Earlier ones are in "Anything that did not match" above.
- Fixed buffers. The original copies a line into 1022 characters, the user and password into 127, the IMAP tag into 30, and decodes into 1000 (HTTP) or 256 (SMTP) bytes. The recreation keeps every value whole.
- HTML reports are deleted when the tool exits (S-M20, lead decision), because they hold passwords. The original writes `report.html` beside its exe, or in `%TEMP%` when the exe folder carries the read-only attribute, and leaves it. The recreation writes a uniquely named file in `%TEMP%`.
- XML cells lose C0 controls other than tab, CR and LF.
- Copied text is kept out of clipboard history and cloud sync.
- The recreation-only `/s*` switches exit 1 when the file cannot be written, and `/selftest` fails on a write error.
- A failed save shows the original's error box, which the recreation did not show before. This restores the original rather than departing from it.
