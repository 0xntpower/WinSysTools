# Strings (Sysinternals) - reconstruction notes

Console recreation of the Sysinternals **Strings** utility, version 2.54. This is
a command-line tool, not a WTL GUI, so the toolbar, light-mode, and window-geometry
conventions of the NirSoft tools do not apply. Source lives at `src/Strings/`
(`Strings.cpp` plus `Strings.vcxproj`), built as an x64 and Win32 console
Application with the static CRT.

Original binary: `targets/sysinternals/strings64.exe`
(MD5 `e911a217d43ff6c453785e5606b46ce5`, SHA-256
`05dbb43499bcff44424c7ac2d987ea9e9742cd90afe360e84ba0bccade17f71b`).

## What it does

Scans a file, a wildcard, or a directory for runs of printable ASCII (`-a`) and
little-endian Unicode (`-u`) characters at least a minimum length long (`-n`,
default 3) and prints each run on its own line. Switches: `-a`, `-u`, `-b <bytes>`,
`-n <length>`, `-o` (print offset), `-f <offset>` (start offset), `-s` (recurse),
`-nobanner`, `-accepteula`, plus one file or directory or wildcard argument.

## Reverse engineering (IDA idalib MCP primary)

Key functions and globals recovered from the binary:

| Address | Role |
|---------|------|
| `0x140003EF0` | `main` - argument parse, path resolve, result summary |
| `0x1400037E0` | core per-file scan (the byte-accurate heart) |
| `0x1400033B0` | directory and wildcard walker, recursion for `-s` |
| `0x140003DC0` | usage printer |
| `0x140001050` | banner printer, strips `-nobanner` |
| `0x140002160` / `0x140002400` | EULA check, strips `-accepteula`, registry flag |

### Scan algorithm (`0x1400037E0`)

The file is read in windows of `0xFFFF` bytes into a `0x10000` buffer. Two run
trackers advance together over the window, one for ASCII and one for Unicode.
Each is gated by `(other == -1 || pos - other < minLen)`, so once one kind
reaches the minimum length the other kind is suppressed for that span. This is how
the original avoids reporting the same span twice.

- ASCII printable test is a plain inclusive range `0x20..0x7E`, written in the
  binary as `(unsigned char)(c - 32) > 0x5E` for the non-printable case.
- Unicode printable test reads the little-endian 16-bit value and calls the CRT
  `_ismbcprint`, with an explicit allow for `0x7E` (`~`) which that routine rejects.
  The recreation calls the same `_ismbcprint` so the classification is identical.
- A Unicode run prints the low byte of each wide character, which for UTF-16LE
  ASCII is the readable character. The recreation writes those low bytes directly.

Boundary handling: on a full window with a run still open, the original rewinds
the file to the run start and re-reads, so a run that straddles a 64 KB window is
seen whole. An offset base is carried and adjusted through the rewind so printed
offsets stay anchored to the scan start. The recreation ports this verbatim, which
is why the multi-window `notepad.exe` and `kernel32.dll` outputs match byte for byte.

### Output format

- Line ending is CRLF. The original writes to stdout in the default mode, so each
  terminating `\n` becomes `\r\n`. The recreation keeps stdout in that mode.
- With `-o`, the offset is decimal, zero padded to a minimum width of 4, as
  `%04u:` inside a window and `%04d:` at a window flush. The two produce identical
  output for non-negative offsets.
- With a wildcard or `-s`, each line is prefixed with the full file name and `: `.
- The offset with `-f` is relative to the scan start, not the absolute file offset.
- `-b` scans at most that many bytes from the start or from the `-f` point.

### EULA and registry

`-accepteula` (or a prior accepted run) lets the tool run unattended and writes
`HKCU\Software\Sysinternals\Strings\EulaAccepted` as REG_DWORD `1`. The recreation
reads that value, and on `-accepteula` creates the key and writes it. A first run
with neither prints the accept notice to stderr and exits with code 1, matching the
original's headless path.

### Integer parsing

`-n`, `-f`, `-b` go through the CRT integer parse (base 10, like `atoi`). A value
that parses to `0` is rejected with usage, so `-f 0x04` and `-f 0` both print usage.
Defaults in `.data`: `minLen = 3`, `maxBytes = -1` (scan to end), `startOffset = 0`.

## Validation (byte for byte vs the original)

Each case ran the original and the Release x64 rebuild with the same arguments plus
`-nobanner -accepteula`, captured raw stdout bytes through `cmd` redirection, and
compared SHA-256. The Debug x64 build was checked on the switch cases as well and
matched the original on every one.

| Case | Input | Switches | Result |
|------|-------|----------|--------|
| default | sample.txt | none | match |
| ascii | sample.txt | -a | match |
| unicode | sample.txt | -u | match |
| min length | sample.txt | -n 5 | match |
| offset | sample.txt | -o | match |
| ascii+offset | sample.txt | -a -o -n 4 | match |
| unicode+offset | sample.txt | -u -o | match |
| default | notepad.exe | none | match |
| ascii | notepad.exe | -a | match |
| unicode | notepad.exe | -u | match |
| offset | notepad.exe | -o | match |
| ascii+offset | notepad.exe | -a -o -n 8 | match |
| default | kernel32.dll | none | match |
| offset | kernel32.dll | -o | match |
| unicode | kernel32.dll | -u -n 6 | match |
| start offset | notepad.exe | -a -o -f 40000 | match |
| byte limit | notepad.exe | -a -o -b 20000 | match |
| start+limit | kernel32.dll | -o -f 1000 -b 5000 | match |
| wildcard | tree\*.txt | -a -o | match |
| wildcard star | tree\* | -a | match |
| recurse | tree | -a -s -o | match |
| recurse unicode | tree | -u -s | match |

All 22 cases are byte identical. `notepad.exe` (360 KB) and `kernel32.dll`
(862 KB) exercise the multi-window rewind path. The usage lines, the
`No matching files were found.` and the `No strings found.` stderr messages also
match. The usage first line differs only where it echoes its own executable path,
which is correct.

## Deviations from the original

- **No `-q` switch.** Version 2.54 has no `-q`. The argument parser treats an
  unrecognized token as the path, so the original prints usage when `-q` is given.
  The recreation matches that, rather than inventing a switch the binary lacks.
- **No stdin scan.** Version 2.54 requires a file, directory, or wildcard argument.
  A bare pipe into the tool prints usage. The recreation matches.
- **EULA front end.** The original's RichEdit accept dialog and the IoT and Nano
  Server console Y/N prompt are not reproduced. The headless path matters here, so
  the `-accepteula` switch, the registry flag, and the first-run notice are what the
  recreation carries.
- **Path buffers.** The original uses fixed 272-byte path buffers. The recreation
  uses `std::string` for the walker so a long path is not truncated. This is a
  fidelity improvement over a buffer defect and does not change extracted output.
- **Banner source.** The original reads its banner strings from its own version
  resource. The recreation hardcodes the same lines with version 2.54. With
  `-nobanner` the banner never prints, and the hardcoded content matches the
  original's banner otherwise.

## Refactor into units (HRC v1.1)

`Strings.cpp` was split into a thin entry point plus four single-concern headers,
mirroring the `PsService` layout:

- `StringsUtil.h` -- scan constants, the `Config` state, the RAII `ScopedHandle`,
  the stdout-pipe probe, and the printable classifiers.
- `Scan.h` -- the per-file byte walker (`ScanFile`) and the directory/wildcard
  walker (`Walk`).
- `Usage.h` -- the message-stream selector and the usage printer.
- `CommandLine.h` -- the switch matcher, the argv strip, and the EULA gate.
- `Strings.cpp` -- the banner constants, `PrintBanner`, and `main`.

Every moved free function and global is `inline` inside `namespace strings`, and
classes are unchanged. The motion is behaviour-preserving, and the five files were
run through the HRC `.clang-format` Allman config. Both x64 configurations rebuild
clean (the one benign `/Ob3` notice from the shared targets).

Re-validated after the split against the original with matching arguments:
`notepad.exe`, `version.dll` (default and `-u -o -n 6`), and `-?`. Every scan case
produced byte-identical stdout (SHA-256 equal). The `-?` output matches on all
lines but the first, which echoes the tool's own executable path, as it should.

## Build

VS 2022 Community MSBuild, PlatformToolset v143, `LanguageStandard stdcpp20`,
`CharacterSet Unicode`, SubSystem Console, static CRT (`/MT` Release, `/MTd` Debug).
The repo `Directory.Build.targets` adds the Release hardening and speed flags, so the
project does not repeat them. All four configurations build clean (one benign
`D9025 /Ob2 overridden by /Ob3` notice from the shared targets). Built from
`sysinternals.sln`.

Status: done and validated.

## Exit codes

| Code | When |
|------|------|
| 0 | the scan ran, including "No matching files were found." and "No strings found." |
| -1 | usage: no argument, `-?`, a second path, a missing or zero `-b`, `-f` or `-n` value |
| 1 | the EULA is not accepted (first run without `-accepteula`), or an argument cannot be represented in the ANSI code page (2026-11-22) |

The 2026-11-22 table below carries the exit code of each case.

## Elevation

The manifest is `asInvoker`, as the original's. Strings reads only what the
caller can open, and every validation run here was unelevated. Run elevated it
reads protected files, which is why `-s` no longer follows junctions (below).

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the
copyright and company lines. Banner rows in the validation table above predate
that change. Every row run with `-nobanner` still holds.

## Review fix pass (2026-11-22)

Rows C-H1, C-M3, C-L7, S-L30, S-L31, S-L18, B-M5, B-L3, A-M3, T-H6, T-M5, D-H1,
D-H4, D-M5 and D-M7 of the review.

### What changed

- **Buffered output (C-H1).** stdout gets a 64 KiB full buffer at start. On a
  console or NUL the CRT left it unbuffered, so each character of a string was
  its own write. stdout is flushed before the closing stderr lines, and the
  progress dots still flush as before. ASCII runs are written with one `fwrite`.
- **Printable table (C-M3).** `IsPrintableWide` answers from a 65,536-entry table
  filled once from `_ismbcprint`, the same answer per value. Strings never calls
  `setlocale` or `_setmbcp`, so the table sees the code page every call would.
- **One buffer, one directory pass (C-L7).** The 64 KiB read buffer lives in
  `Config` and is zeroed once per run, with the byte past each first read cleared
  so a short file never sees the previous file's byte. Subdirectories are taken
  from the same `FindFirstFileExA` pass (standard info, large fetch) that scans the
  files when the two patterns are the same, which is every level but a top-level
  wildcard.
- **Offsets (S-L31).** The scan position is 64-bit, so nothing overflows past
  2 GiB. It is printed as the original prints it: the low 32 bits, `%04u` inside
  a window and `%04d` at a window flush. A 5 GiB sparse file confirmed the
  original wraps at 4 GiB (`4500000000` prints as `205032704` in both).
- **Handles (B-L3).** Files use `rews::UniqueFile`. Find handles use a local
  `FindClose` trait. The old shared wrapper passed find handles to `CloseHandle`,
  which leaked them.
- **EULA (A-M3).** The gate is `common\Eula.h` with the original's data:
  `HKCU\Software\Sysinternals\Strings` only, a nonzero REG_DWORD, written on every
  accepted run, the console notice on stderr. The text and bytes are unchanged.
- **Error text (S-L18).** "Failed to open" formats its system message with
  `FORMAT_MESSAGE_IGNORE_INSERTS`.
- **Entry (B-M5).** `main` is `AnsiMain`, entered through `wmain` and
  `rews::RunAnsiMain`.

### S-L30, fixed the original's way

The review asked to reject `-b` below 1. The original does not: run on
`notepad.exe` with `-b -5`, `-b -1`, `-b -100000` and `-b -2147483648` it scans the
whole file each time. The rebuild read nearly 4 GiB into the 64 KiB buffer for a
negative value (a `/GS` fail-fast or an empty result). Now any negative `-b`
means scan to the end, which matches the original byte for byte and removes the
overrun. `-b 0` still prints usage, as in both.

### Deliberate deviations

1. **Junctions under `-s` (S-L31).** A directory that is a reparse point (a
   junction or a directory symbolic link) is not descended into. The original
   follows them, checked 2026-11-22 on a tree holding a junction out of itself
   and one back to its root: the original printed the outside file and walked
   the loop until the paths reached `MAX_PATH` (13,339 bytes). The rebuild prints
   each real file once (434 bytes). A tree without reparse points prints the
   same, checked over 31 MB of output from the PowerShell Modules folder.
2. **Unrepresentable arguments (B-M5).** An argument the ANSI code page cannot
   hold exactly is refused with one line on stderr and exit 1, where the CRT's
   best fit used to map it to another character.

### Validation

| Case | Original | After | Exit |
|------|----------|-------|------|
| usage, `-?`, `-b 0` | usage | identical but the echoed exe path | -1 |
| `notepad.exe -o`, `kernel32.dll -u -n 8`, `kernel32.dll -a -o -f 40000 -b 70000` | | identical | 0 |
| `System32\*.ini -o -n 5` (1.15 MB) | | identical | 0 |
| `-s -n 10` over `WindowsPowerShell\v1.0\Modules` (31 MB) | | identical | 0 |
| 3 GiB and 5 GiB sparse files, `-o -n 6` | | identical | 0 |
| `-b -5`, `-b -100000` and the other negatives | whole file | identical (the old rebuild printed nothing) | 0 |
| junction tree `-s`, `-s -o`, a wildcard with `-s` | follows the junctions | each file once, see deviation 1 | 0 |
| missing file | | identical | 0 |

`tests\StringsTests` (Debug and Release for both platforms, Asan, Analyze): the
table against `_ismbcprint` for all 65,536 values, scans of invented files whose
expected bytes are the original's output on the same files, the shared buffer
after a longer file, the 32-bit offset forms past 2 GiB and 4 GiB, a run across
the 64 KiB window edge, and the walker with and without a top-level wildcard.
`integration.ps1` checks the junction tree, a 5 GiB sparse file against the
original and a negative `-b`. `regress.cases.psd1` adds usage and the `-b` and
`-f` edges on a seeded file to the shared window-edge set. The perf probe writes
4 MiB of words to NUL and to a file: 1,472 ms against 407 ms before, 261 ms
against 404 ms after, a ratio of 0.83 against a budget of 3.
