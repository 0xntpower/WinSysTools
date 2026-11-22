# PsLogList (Sysinternals psloglist64.exe v2.82)

Source-accurate C++20 console reconstruction. Dumps the records of an event log
on a local or remote NT system through the classic `ReadEventLog` API, resolving
each record's message from the source's registered message DLLs. Reuses the shared
PsTools command-line front end for the banner, the EULA gate, alternate
credentials, the error printer, the local computer name, the hidden password
prompt, and the target iteration.

- Original: `targets/sysinternals/psloglist64.exe` (x64, MSVC, static CRT, console)
- Rebuild: `src/PsLogList/` (thin `PsLogList.cpp` plus the `LogListUtil.h`,
  `CommandLine.h`, `Usage.h`, `EventMessage.h`, and `EventLog.h` units) over
  `src/common/PsTools.h`, project `src/PsLogList/PsLogList.vcxproj` (console, v143,
  stdcpp20, Unicode, static CRT)
- Engines: IDA idalib MCP primary. The whole tool decompiled cleanly, so the rea
  cross-check was not needed.

## What it does

```
Usage: psloglist [\\computer[,computer2[,...] | @file] [-u username [-p password]]]
       [-s [-t delimiter]] [-m #|-n #|-d #|-h #] [-c][-x][-r][-a mm/dd/yy][-b mm/dd/yy]
       [-f filter] [-i ID,[ID,...]] | -e ID,[ID,...]] [-o source[,...]] [-q source[,...]] <event log>
```

With no event-log argument it dumps the System log. The log can also be
Application, Security, or any named log, and a case-insensitive prefix of the
three built-ins maps to the proper-cased name. The record selection switches are
`-n` (most recent N), `-r` (oldest first), `-d`/`-h`/`-m` (previous N days, hours,
or minutes), `-a`/`-b` (after and before a date), `-f` (keep only types whose
first letter appears in the filter), `-i`/`-e` (include or exclude up to ten event
ids), and `-o`/`-q` (keep or drop records from the named sources, with a trailing
`*` for a substring match). `-s` lists one record per line with a delimiter set by
`-t`, `-x` adds the extended data hex dump, and `-c` clears the log after the dump.
`-accepteula` and `-nobanner` are the standard Sysinternals switches.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `main` 0x140009EC0 | OS gate, banner plus EULA driver, parse, run per computer |
| `sub_140003E90` | Banner plus EULA driver, run before parsing |
| `sub_1400077B0` | PsLogList command-line parse |
| `sub_140009A00` | Usage |
| `sub_140004D30` | Per-computer dumper, the read loop and record formatting |
| `sub_140006A20` | Message formatter, message DLLs and `%%n` parameters |
| `sub_140004B60` | Final `FormatMessage` across each message module |
| `sub_140008560` | Module loader, `LoadLibraryEx` as a data file, cached |
| `sub_1400089D0` | Read a registry string value |
| `sub_140004AA0` / `sub_140008BC0` | `ExpandEnvironmentStrings` and the ADMIN$ remote remap |
| `sub_1400063A0` | Source `-o` and `-q` filter |
| `sub_140008670` | SID to account name via `LookupAccountSid` |
| `sub_140006300` | Clear the log after display via `ClearEventLog` |
| `sub_140003CE0` | Open the remote registry via `LogonUser` and `RegConnectRegistry` |
| `sub_140003FC0` | Print a Windows error code, netmsg.dll for codes 2100 to 2999 (`0x383` past 2100, F0b-1) |
| `sub_140003850` | ForEachComputer, the shared target iterator |
| `sub_140001F50` / `sub_1400041C0` | printf to stdout and fprintf to a stream |

### The record

Each record is the classic `EVENTLOGRECORD`. The dumper reads `RecordNumber` at
offset 8, `TimeGenerated` at 12, the full `EventID` at 20 (its low 16 bits are the
displayed and filtered id), `EventType` at 24, `NumStrings` at 26, `StringOffset`
at 36, `UserSidLength` at 40, `UserSidOffset` at 44, `DataLength` at 48, and
`DataOffset` at 52. The source name follows the fixed header at offset 56, and the
computer name follows the source's terminator.

`TimeGenerated` is a 1970-epoch `time_t`. The original turns it into a FILETIME
with `(t + 11644473600) * 10000000`, converts to local time, and renders the date
and time with `GetDateFormat` and `GetTimeFormat` under `LOCALE_USER_DEFAULT`. The
type word maps to ERROR, WARNING, INFORMATION, SUCCESS AUDIT, FAILURE AUDIT, or
UNKNOWN TYPE, tested bit by bit in that order.

### Read loop

`sub_140004D30` opens the log with `OpenEventLogW`, opens
`HKLM\SYSTEM\CurrentControlSet\Services\EventLog\<Log>` for message resolution,
then reads into a 0x4000 buffer with `EVENTLOG_SEQUENTIAL_READ` plus
`EVENTLOG_BACKWARDS_READ` by default or `EVENTLOG_FORWARDS_READ` under `-r`. It
grows the buffer on `ERROR_INSUFFICIENT_BUFFER` and stops on `ERROR_HANDLE_EOF`,
printing `No records in %s event log on %s.` when nothing was shown. A per-record
guard stops the walk when the record numbers stop being monotonic, which catches a
wrapped log. `-n` stops once the printed count reaches the limit.

### Record selection

A record passes when it clears, in order, the date window (`-a`, `-b`, and the
single `-d`/`-h`/`-m` cutoff compared against the record's local time), the type
filter (`-f` keeps a record whose type's first letter is in the filter string), the
id filter (`-i` keeps only listed ids, `-e` drops listed ids, the two are mutually
exclusive), and the source filter. The source filter splits `-o` or `-q` by comma,
matches each token against the source name exactly or, when the token carries a
`*`, as a case-insensitive substring of the part before the `*`, then negates the
result for `-q`.

### Message resolution

For every record the formatter opens the source subkey under the log key, reads
`EventMessageFile` from the source (falling back to the log's `PrimaryModule` key),
expands the environment variables in each semicolon-separated path, and loads each
DLL with `LoadLibraryEx` as a data file through a process-wide cache. It then calls
`FormatMessage` with `FROM_HMODULE | ALLOCATE_BUFFER | ARGUMENT_ARRAY`, the full
32-bit event id, and the record's insertion strings as the argument array, trying
each module until one resolves. Any `%%n` reference inside an insertion string is
resolved first against `ParameterMessageFile`. When no module resolves the id, the
message is the insertion strings joined with spaces, presented under "Insertion
strings". A final pass folds embedded line breaks, replacing tab, CR, and LF with a
space in one-line mode and a lone LF with a space in full mode.

### Output framing

The field layout was confirmed against the original. Record bodies are redacted
here for privacy. Full mode frames one record as:

```
<Log> log on \\<COMPUTER>:
[NNNNN] <Source>
   Type:     INFORMATION 
   Computer: <COMPUTER>
   Time:     dd/mm/yyyy HH:MM:SS   ID:       NNNN 
   User:     <NAME>\<DOMAIN>
   <message body redacted>
```

Date and time share a line with the id, each line that labels a field carries its
exact leading spaces, and the user field prints the account name, a backslash, and
the domain in that order, which is the order `LookupAccountSid` returns them. The
`-s` one-line form uses the delimiter between every field:

```
NNNNN<d>System<d><Source><d>INFORMATION<d><COMPUTER><d>dd/mm/yyyy HH:MM:SS<d>NNNN<d><NAME>\<DOMAIN><d>"<message body redacted>"
```

## Validation

Original and rebuild (x64 Release) were run with the same arguments and
`-nobanner`, stdout and stderr compared, exit codes compared. The `-r` runs read
the oldest records, which are immutable, so the comparison is byte exact. Volatile
fields did not need normalization because historical records and their timestamps
are stable. No log was ever cleared.

| Case | Result |
|------|--------|
| `/?` usage | identical |
| full `-r -n 10 System` | identical, 61 lines |
| one line `-s -r -n 10 System` | identical, 10 lines |
| tab delimiter `-s -t \t -r -n 400 System` | identical, 400 lines |
| extended data `-x -r -n 8 System` | identical, 153 lines |
| source include `-o Microsoft-Windows-* -r -n 300 System` | identical, 2242 lines |
| source exclude `-q DCOM -r -n 150 System` | identical, 901 lines |
| include id `-i 19 -r System` | identical, 6800 lines |
| exclude id `-e 19 -s -r -n 120 System` | identical, 120 lines |
| Application log `-r -n 40 Application` | identical, 281 lines |
| extended one line `-x -s -r -n 200 System` | identical, 200 lines |
| large forward scan `-r -n 2000 System` | identical, 12023 lines |
| bad argument `-y` | identical usage, 41 lines |
| nonexistent log `NoSuchLogXYZ` | identical error, 3 lines |
| newest default `-n 8 System` | identical |
| banner | identical |

One redacted sample, with the record body removed, confirmed the full-mode and
one-line field layout shown above matches the original byte for byte, including the
date, time, id, and user framing.

### One robustness difference

On `-f e -r -n 120 System` the original stops at 358 complete lines and exits with
code 127, crashing on a specific old WindowsUpdateClient error record during the
forward scan. The rebuild matches the original byte for byte through all 358 lines,
then formats that record and continues to the full request, exiting 0. The crash is
reproducible in the original and does not occur on the newest-first path, where
`-f e -n 20 System` gives the same 134 lines for both. The rebuild is more robust
here. Every other case above is byte exact.

## Build

Superseded 2026-11-22, see "Review fix pass" below: all four configurations
build at `/W4 /WX /permissive-` with no opt-out.

VS 2022 Community MSBuild, v143, x64 Debug and Release, both clean. The repo
`Directory.Build.targets` applies the Release hardening and speed flags. The only
diagnostic is the harmless `D9025 overriding /Ob2 with /Ob3` from those flags.

```
MSBuild src\PsLogList\PsLogList.vcxproj /p:Configuration=Debug   /p:Platform=x64
MSBuild src\PsLogList\PsLogList.vcxproj /p:Configuration=Release /p:Platform=x64
```

## Refactor into units

The single `PsLogList.cpp` was split into a thin entry point plus five headers,
each a `#pragma once` unit under `namespace psloglist` with the free functions and
the module cache made `inline`, the RAII guards kept as classes, and every body
moved unchanged:

- `LogListUtil.h` the Win32 and CRT includes, the tool constants, the `EventLogGuard`
  and `RegKeyGuard` guards, the `Options` struct, and the `Widen` and `ContainsNoCase`
  helpers
- `CommandLine.h` the digit and id-list predicates, the log-name canonicalizer, the
  `-d`/`-h`/`-m` cutoff and `-a`/`-b` date parsing, and `ParseCommandLine`
- `Usage.h` the full original switch list
- `EventMessage.h` the record decode helpers, the message-DLL resolution, the SID
  lookup, and `PrintRecord`
- `EventLog.h` the source and record-selection filters, the log clear, and the
  per-computer read loop

`PsLogList.cpp` keeps the banner and app constants and `main`, and the five headers
are listed in the project's `ClInclude` group. The repo `.clang-format` (Allman, 120
column) was run over the result, the decorative section dividers are gone, and the
sub_ map stays in this file rather than the source banner. Behaviour is unchanged.

x64 Debug and Release both build clean, with only the documented `D9025` `/Ob3`
override. Re-validation ran the original `psloglist64.exe` and the rebuilt Release
exe with the same arguments and compared the bytes:

| Case | Result |
|------|--------|
| `-nobanner -r -n 5 System` oldest five | identical, 31 lines |
| `-nobanner -r -n 5 Application` oldest five | identical, 36 lines |
| `-nobanner -n 5 System` newest five | identical, 35 lines |
| `-nobanner -n 5 Application` newest five | identical, 31 lines |
| `-nobanner -x -r -n 8 System` extended data | identical, 153 lines |
| `-nobanner -s -r -n 10 System` one line | identical, 10 lines |
| `-nobanner -?` usage body | identical, 41 lines |
| `-nobanner -y` bad argument | identical, 41 lines |
| `-nobanner NoSuchLogXYZ` missing log | identical, 3 lines |

The banner first line (`PsLoglist v2.82 ...`) matches. The copyright and author lines
differ by design, as the recreation does not carry the Sysinternals copyright, which
is the pre-existing banner deviation noted below.

## Shared framework reuse

PsLogList reuses `src/common/PsTools.h` (read-only) for `PrintBanner`, `StripFlag`,
`AcceptEula`, `PrintSystemError`, `LocalComputerName`, `PromptHiddenPassword`,
`RemoteConnect`, `RemoteDisconnect`, and `ForEachComputer`. Nothing was added to
the shared header. The parser, the record read and format, the message resolution,
the SID resolution, the record selection filters, and the clear path are all local
to the PsLogList units, because the tool's grammar is far richer than the shared
account-list parser.

## Deviations

1. **Scope of switches.** The record-read, message-format, and record-selection
   switches are reproduced in full. The event-file and listing modes are out of
   scope and reported through usage when passed: `-g` (export an evt file), `-l`
   (read a saved evt file), `-w` (wait for new events), and `-z` (list the
   registered logs). The full original usage still lists them for fidelity.
2. **Remote message DLLs.** The original rewrites a remote source's message DLL
   paths onto the target's ADMIN$ share (`sub_140008BC0`) to resolve messages from
   the remote machine. The rebuild reads the remote registry through
   `RegConnectRegistry` and loads the message DLLs from the local file system, so
   remote message resolution is faithful only when the target carries the same
   DLLs. The remote path is validated locally only, as allowed.
3. **Original crash on one record.** The original crashes on a specific record
   during a `-r` forward scan of the System log, as recorded under validation. The
   rebuild handles the record and continues. This is a robustness improvement, not
   a format difference.
4. **Error exit codes.** The original returns the per-computer callback code
   directly, which is 1 on an open failure and 2 on a registry open failure. The
   rebuild folds any dump failure to 1 through the shared target iterator. Success
   is 0 and usage is -1 in both. Since 2026-11-22 a read that fails part way also
   exits 1, see "Review fix pass".
5. **Error-message flags.** Superseded 2026-11-22. `pstools::PrintSystemError`
   now passes `FORMAT_MESSAGE_IGNORE_INSERTS` as `sub_140003FC0` does (F0b, S-L18),
   so this is no longer a difference.
6. **OS version gate.** The original's Windows XP or higher check is dropped as
   always true on supported systems.
7. **Banner source.** The banner fields and version are fixed constants rather than
   read from a version resource at run time. The output is identical.

## Note on scope

Built from `sysinternals.sln`.

## Elevation

The manifest is `asInvoker`, as the original's. A standard user reads the System
and Application logs. The Security log needs an elevated run (the
`SeSecurityPrivilege` the log's ACL asks for), and so does `-c` on any log. Every
validation run in this note was unelevated.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the
copyright and company lines. Banner rows in the validation table above predate
that change. Every row run with `-nobanner` still holds.

## Review fix pass (2026-11-22)

Rows S-M8, S-M9, T-H2, C-H2, C-M2, C-L1, C-L2, S-L12, 1A-L24, B-L9, B-L3, B-L4,
D-M14, S-L8, S-L18, B-M2, B-M5, T-H6, D-M9 and F0b-6 of the review.

### What changed

- **Record parsing (S-M8, B-H2, D-M14).** Every record now goes through
  `ParseRecord` (`EventMessage.h`), which reads it through `common\ByteReader.h`.
  The header is copied out, `Length` must hold the header and fit the batch, the
  source and computer names and each of `NumStrings` strings must end inside the
  record (`strnlen` to the record end), the SID must lie inside the record, pass
  `IsValidSid` and fit `UserSidLength`, and the data must lie inside the record.
  The rest of the tool reads a record only through the `RecordView` it returns.
  Both headers carry the trust contract as a comment.
- **Read buffer (C-L1, S-M8).** One `0x7FFFF` buffer, the most `ReadEventLog`
  accepts, in place of `0x4000` grown to whatever the server asked for. About 40
  reads instead of about 1,300 for a 41k-record log.
- **Inserts (S-M9, S-L18).** The argument array always holds 99 slots. Slots past
  the record's strings hold the literal text `%n`, so a template that asks for
  more inserts than a record carries prints `%5` where the original reads stray
  memory. Parameter messages are formatted with `FORMAT_MESSAGE_IGNORE_INSERTS`,
  so a `%1` inside one stays text.
- **Caches (C-H2, C-M2).** One `DumpCache` per dump keeps each source's message
  modules and each SID's account, keyed by the SID bytes. `LookupAccountSid` is
  called once into stack buffers, with the two-call path as the fallback for a
  longer name.
- **One write per record (C-L2).** `FormatRecord` builds the record's text and
  `PrintRecord` writes it with one `fwrite`.
- **Handles (B-L9, B-L3, B-L4).** The guards are `common\UniqueHandle.h` types
  (move-only), with a local `CloseEventLog` trait. Registry keys open with
  `RegOpenKeyExA` and `KEY_READ`. The names stay ANSI because the record names
  come from `ReadEventLogA`.
- **Switch values (1A-L24, B-M2).** `-n`, `-d`, `-h` and `-m` parse with
  `std::from_chars`, and the span is clamped before the multiplication.
  `sscanf_s` replaces `sscanf`, and the `RewsCrtDeprecated` opt-out is gone.
- **Entry (B-M5).** `main` is `AnsiMain`, entered through `wmain` and
  `rews::RunAnsiMain`. The `-p` password is wiped when the program ends.

### Deliberate deviations

1. **C0 controls (S-L8).** Source, computer, account and message text print a C0
   control other than tab, CR and LF as `.`. The original writes them raw, checked
   2026-11-22 on a seeded record: it printed `1B 5B 33 31 6D` and `07` straight to
   the console, a terminal escape sequence taken from the log. Records without
   such bytes print the same. The other half of S-L8, doubling embedded quotes in
   `-s`, is not done: the original prints quotes as they are, and ordinary
   records carry quotes, so doubling them would change `-s` output for normal
   logs.
2. **Malformed records (S-M8).** A record whose length cannot hold its header or
   runs past the batch stops the dump. A record with a field outside it is
   skipped. Both print `Error reading <log> event log on <computer>:` with the
   system text for `ERROR_INVALID_DATA`, the original's own read-error form. The
   original loops forever or crashes on such records. Real logs never hold one.
3. **No clear after a failed read (S-L12, Q-M19).** `-c` clears the log only when
   the read loop ended without an error, and the dump then exits 1. The original
   clears whatever happened, which loses records nobody saw.
4. **Spans before 1601 (1A-L24).** `-d`, `-h` or `-m` with a span reaching before
   1601 keeps every record. The original's multiplication overflows and wraps the
   cutoff into the future, so it showed no record at all (`-h 99999999999` printed
   only the header in both before this pass).
5. **Unrepresentable arguments (B-M5).** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1, where the CRT's best fit
   used to map it to another character.

### Exit codes (F0b-6)

0 when every target was read, -1 on a usage error, 1 when the EULA is declined,
when a dump failed (open, registry key, read error, malformed record), when an
`@file` cannot be opened or holds no target, and when an argument cannot be
represented. With several targets the shared iterator returns success only when
every target succeeded, where the original returns success when any did (1B-L4,
kept on purpose in `common\PsTools.h`). An unopenable `@file` exits 1 as in the
original (S-L45, `f3651ac`), and an `@file` line longer than 259 characters is
one target, not two.

### Validation

Synthetic records, written to the Application log under unregistered source names
(no registration, nothing to remove, no log cleared): an information record with
a SYSTEM SID, two strings and 40 data bytes, a warning with nothing optional, a
success audit with CRLF and LF in its strings, and an error record with `%%1`
in an insertion string, no parameter file, and ESC and BEL bytes.

| Case | Original | Before | After |
|------|----------|--------|-------|
| full, `-s`, `-x`, `-s -x -t \t`, `-f w`, `-i`, `-e` over the first three | exit 0 | identical to the original | identical to the original |
| `-?`, `-y`, `-t` without `-s` | exit -1 | identical | identical |
| `NoSuchLogXYZ` | exit 2 | same text, exit 1 | same text, exit 1 |
| `@missing.txt` | exit 1 | identical | identical |
| the `%%1` record | heap corruption, exit `0xC0000374` | printed, controls raw | printed, controls as `.` |
| `-h 99999999999` | header only | header only | the record |
| real System and Application records, 1,500 over six forms | | identical | identical to the original and to before |

`tests\PsLogListTests` (Debug and Release for both platforms, Asan, Analyze) has
140 checks: hostile lengths, unterminated names and strings flush against a
no-access page, SID and data fields outside the record or wrapping, 20,000 random
mutations, and messages resolved from a message table built by `mc.exe` from
`PsLogListTests.mc` through a throwaway HKCU key (too few inserts, `%99`, `%%101`
to a parameter message holding `%1`, an unknown id, an unknown source), the
record text in full, one-line and `-x` form, the C0 mask, one lookup per SID and
per source, and the switch parsing. `integration.ps1` seeds the records above and
compares the rebuild with the original byte for byte when `REWS_TARGETS` is set.
The perf probe measured 2,000 System records at 133 us each through quietrun,
872 ms before the caches and 168 ms after for the same run.
