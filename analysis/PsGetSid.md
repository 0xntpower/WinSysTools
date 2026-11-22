# PsGetSid (Sysinternals PsGetsid64.exe v1.46)

Source-accurate C++20 console reconstruction. Displays the SID of a computer or
user account, or translates a SID back to its account name, with the shared
PsTools command-line front end. This is the first PsTools binary reconstructed,
so the shared framework was factored into `src/common/PsTools.h` for the rest of
the suite to reuse.

- Original: `targets/sysinternals/PsGetsid64.exe` (x64, MSVC, static CRT, console)
- Rebuild: `src/PsGetSid/PsGetSid.cpp` plus `src/common/PsTools.h`, project
  `src/PsGetSid/PsGetSid.vcxproj` (console, v143, stdcpp20, Unicode, static CRT)
- Engine: IDA idalib MCP primary. rea not needed, the logic decompiled cleanly.

## What it does

```
Usage: psgetsid64 [\\computer[,computer2[,...] | @file] [-u Username [-p Password]]] [account | SID]
```

With no account argument it reports the machine SID. With an account name it
reports that account's SID. With a SID string it reports the matching account.
The target can be the local system, one or more remote computers, a wildcard for
the whole domain, or a response file. `-u` and `-p` supply alternate credentials
for the remote computers. `-accepteula` and `-nobanner` are the standard
Sysinternals switches.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `main` 0x1400062E0 | OS gate, read local name, parse args, prompt password, run per computer |
| `sub_1400036D0` | Banner plus EULA driver, run before parsing |
| `sub_1400029E0` | Banner printer, strips `-nobanner` from argv |
| `sub_140002C90` | Short banner from the version resource |
| `sub_140001B90` | EULA satisfied check (stored flag or `-accepteula` present) |
| `sub_140001CC0` / `sub_140001C20` | Read the EULA flag from the registry |
| `sub_1400020E0` / `sub_140002300` | Strip `-accepteula`, prompt or dialog, write the flag |
| `sub_140005770` | Parse the shared command line |
| `sub_140003190` | Iterate the target list (`@file`, `*`, comma list, single) |
| `sub_140005EA0` | Per-computer worker |
| `sub_1400053C0` | Translate account to SID, or SID to account |
| `sub_140004B40` | Machine SID from the LSA account-domain policy |
| `sub_140004DC0` | Build a SID string (0x hex authority when the top word is set, else decimal) |
| `sub_140004900` | Parse a SID string into a binary SID |
| `sub_1400059D0` | Remote machine SID through the GETSIDSV service over a named pipe |
| `sub_1400040F0` / `sub_1400041C0` | Connect and disconnect `\\computer\IPC$` with credentials |
| `sub_140003800` | Print a Windows error code, netmsg.dll for codes 2100 to 2483 |
| `sub_140006090` | Usage |

### The shared PsTools command-line framework (`src/common/PsTools.h`)

The front end is identical across the PsTools binaries, so it was recovered as a
header-only unit. It owns:

- **Banner**. Format `\n%s v%s - %s\n%s\n%s\n\n` from five version-resource
  fields (InternalName, FileVersion, FileDescription, LegalCopyright,
  CompanyName). It goes to stdout when stdout is a pipe, otherwise to stderr, so
  a redirect to a file keeps stdout clean. `-nobanner` suppresses it.
- **EULA gate**. Accepted when the suite-wide flag is set under HKLM or HKCU
  `Software\Sysinternals`, or the per-tool flag under
  `HKCU\Software\Sysinternals\<app>\EulaAccepted` (DWORD). `-accepteula` or a
  console Y/N prompt records it, then the run proceeds. A decline prints
  `Eula declined.` and exits 1.
- **Target parsing**. A leading `-` or `/` is a switch, `@` names a response
  file, `\\` prefixes a computer, anything else is the account or SID. `-u`
  needs a computer target and `-p` needs `-u`. With no computer the target is
  the local machine. `-u` without `-p` prompts for a hidden password.
- **Target iteration**. `@file` reads one computer per line, `*` enumerates the
  domain with NetServerEnum, a comma list splits, a single name is called
  directly. A `\\computer:` header is printed before each in the multi forms.
- **Alternate credentials**. WNetAddConnection2A to `\\computer\IPC$` with the
  supplied user and password, and the matching cancel.
- **Error reporting**. FormatMessage, loading netmsg.dll for the LANMAN error
  range, written to stderr.
- **Local identity** and the **hidden password prompt**.

### Exit codes

0 when every target succeeded. A single target that fails returns -1. A list
(`@file`, `\\*` or a comma list) returns 1 when no target succeeded, when the
`@file` cannot be opened, when it names no computer, or when domain enumeration
fails. A usage error returns -1 and `Eula declined.` returns 1. These are the
original's codes (IDA on `sub_140003190` and `main`, read by F0b) with one
exception: a list where some targets failed and some succeeded returns 1, where
the original returns 0 because one succeeded (1B-L4, the shared fold in
`PsTools.h` keeps all-succeeded on purpose, a deliberate deviation). An `@file`
line is read whole whatever its length, where `PsGetsid64` splits a line of 260
or more characters into two targets.

### SID logic

The account-to-SID path calls `LookupAccountNameA(computer, name)` (since
2026-11-22 into buffers already the largest SID and domain size, so one call,
C-L3), converts the SID to a string, and prints
`SID for domain\name:` (or `SID for name:` when the typed name already has a
backslash) followed by the SID. The SID-to-account path parses the SID,
calls `LookupAccountSidA`, and prints `Account for SID:` followed by the use
type and `domain\name`. The machine SID path opens the LSA policy and reads the
account-domain SID from `PolicyAccountDomainInformation`. The rebuild uses
`ConvertSidToStringSidA` and `ConvertStringSidToSidA` for the SID string
conversions. Their output matches the original's hand-built format byte for
byte (decimal identifier authority, or a 12-digit 0x form when the high word is
set), so the shown SIDs are identical while the code stays idiomatic.

One detail worth keeping: the local machine SID line carries a leading carriage
return (`\rSID for \\NAME:`) and is preceded by a line-clear written to stderr
(a bare `\r\r` when output is redirected). The rebuild reproduces both, so
stdout and stderr match exactly.

## Validation

Original and rebuild (x64 Release) run with the same arguments and `-nobanner`,
stdout and stderr compared byte for byte, exit codes compared. All deterministic
on the local machine. No real external account or credential was used.

| Arguments | stdout | stderr | exit |
|-----------|--------|--------|------|
| (none, machine SID) | identical | identical | 0 / 0 |
| `Administrators` | identical | identical | 0 / 0 |
| `SYSTEM` | identical | identical | 0 / 0 |
| `Users` | identical | identical | 0 / 0 |
| `Everyone` | identical | identical | 0 / 0 |
| `S-1-5-18` | identical | identical | 0 / 0 |
| `S-1-5-32-544` | identical | identical | 0 / 0 |
| `S-1-5-32-545` | identical | identical | 0 / 0 |
| `NoSuchUser_zzz123` | identical (error path) | identical | -1 / -1 |
| banner, no `-nobanner` | identical | identical | 0 / 0 |

Sample outputs reproduced exactly:

```
SID for BUILTIN\Administrators:
S-1-5-32-544

Account for S-1-5-18:
Well Known Group: NT AUTHORITY\SYSTEM

SID for \Everyone:
S-1-1-0
```

The EULA flag write was checked against the original. Both the original and the
rebuild create `HKCU\Software\Sysinternals\PsGetSid\EulaAccepted` as DWORD 1 on
`-accepteula`, and both then run headless with no prompt.

## Build

VS 2022 Community MSBuild, v143, Debug and Release for x64 and Win32, all four
clean at the repo policy (`/W4 /WX /permissive-`). `tests\build-matrix.ps1 -Only
PsGetSid` builds all four.

```
MSBuild src\PsGetSid\PsGetSid.vcxproj /p:Configuration=Debug   /p:Platform=x64
MSBuild src\PsGetSid\PsGetSid.vcxproj /p:Configuration=Release /p:Platform=x64
```

## Deviations

1. **Remote machine SID over the GETSIDSV service**. The original deploys a
   bundled GETSIDSV helper to the remote `ADMIN$`, starts it through the SCM,
   then reads the SID from its `\pipe\getsidsv` named pipe. That helper binary
   is out of scope, so the rebuild reproduces the faithful client half (the
   260-byte request and response, the status DWORD, the SID string, and the exact
   error path) and leaves the service auto-deploy unreproduced. Validation was
   local only, as allowed.
2. **SID string parsing**. The rebuild uses `ConvertStringSidToSidA`, which is
   stricter than the original's lenient hand parser. A malformed SID string that
   the original would still hand to `LookupAccountSid` (then report
   `Error querying SID:`) instead reports
   `Error: The SID specified is not a valid SID.` here. Well-formed SIDs are
   identical. Both are stderr error paths that exit nonzero.
3. **EULA interactive fallback**. The rebuild uses the console Y/N prompt that
   the original falls back to on headless hosts. The GUI RichEdit dialog is not
   reproduced, which a console tool does not need.
4. **Multi-target aggregate**. The original's return folds to any-succeeded. The
   rebuild returns all-succeeded, so a list with a failed target exits 1. See
   Exit codes above.
5. **OS version gate**. The original's "Windows XP or higher" check is dropped as
   always true on supported systems.
6. **Banner source**. The banner fields and version are fixed constants rather
   than read from a version resource at run time. The output is identical.

## Note on scope

Built from `sysinternals.sln`.

## Helper pipe opened at identification level (2026-11-22)

The client for the helper pipe, which the recreation never installs, now opens it with `pstools::kHelperPipeFlags` (`SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION`). Before, whoever created the pipe first received an impersonation token for the caller, usually an elevated admin. The error path when no helper is present is unchanged. The constant was checked with the squatter on `\\.\pipe\pskllsvc` against PsKill, which shares it, not against this tool: flags 0 hand it an Impersonation token, the new flags and the rebuilt `pskill \\. ...` hand it Identification only. PsGetSid itself was first run against a squatter on `\\.\pipe\getsidsv` in the 2026-11-22 fix pass below. A squatter can still forge a whole reply, and a short or unterminated one is review item S-M24, fixed below.

## Review fix pass (2026-11-22)

Changes, each with its review row:

- **Helper replies (S-M24, T-M10).** The reply parser and the pipe exchange
  moved to `SidPipe.h` so PsGetSidTests can compile them. The reply must be
  exactly 0x104 bytes, read through `ByteReader`, and the SID text ends at the
  first NUL or at the end of the packet. Before, the tool printed the buffer
  with `%s` and no terminator check, so a squatter's unterminated reply ran
  `printf` past the 260-byte stack buffer. A short reply is now `Error
  communicating with psgetsid service` with `ERROR_INVALID_DATA`.
- **Pipe timeout (C-L9).** The pipe is opened overlapped, and the write and the
  read each wait at most 60 seconds, after which the I/O is cancelled and the
  same error path prints the wait-timeout message.
- **Lookups (C-L3).** `LookupAccountNameA` and `LookupAccountSidA` get buffers of
  the largest SID and 257 characters up front, one call instead of a size probe
  and a fetch, with a second try at the reported size if that is ever short.
- **List exit codes (S-L45 follow-up).** `ForEachComputer` returns one bool, and
  F0b's change mapped every failure to -1. `main` now maps a failed list form
  (`@file`, `\\*`, comma list) to 1, the original's code. A missing `@file` and
  an `@file` with no computer exit 1 again, as `PsGetsid64` does.
- **Console line clear (C-L8).** `ClearLine` is one `fprintf` and keeps the
  caller's last error.
- **Handles (B-L3 class).** The pipe is a `rews::UniqueFile`, the SID string and
  the converted SID are owned by `rews::UniqueLocal`.
- **Entry point (B-M5).** `main` became `AnsiMain` behind a `wmain` that calls
  `rews::RunAnsiMain`.
- **Banner comment (D-M9).** Now says the last two banner slots carry the
  recreation credit.

### Deliberate deviations (2026-11-22)

1. **Short, unterminated or late helper replies.** A reply shorter than the
   packet, or none within 60 seconds, is a failure, and the SID text is cut at
   the packet end. The original waits forever, accepts any length and reads to
   the first NUL wherever it is.
2. **Last error kept across the line clear.** The original prints
   `The handle is invalid.` for every connect error when stdout is not a console,
   because its line clear overwrites the error first. The rebuild prints the real
   error, for example `The system cannot find the file specified.`.
3. **Unrepresentable arguments.** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1 (B-M5).

### Validation (2026-11-22)

- `tests\build-matrix.ps1 -Only PsGetSid`: 4 of 4 clean, `check-hardening` 4
  binaries clean.
- `tests\run-tests.ps1 -Only PsGetSidTests`: Debug and Release for Win32 and x64
  and Asan x64 pass, Analyze x64 builds clean. The reply parser at 0, 2, 4, 0x103,
  0x104 and 0x105 bytes on `GuardedBuffer`, an unterminated packet flush against
  a no-access page, and the exchange against an in-process helper (whole,
  unterminated, two bytes, closed, never answering).
- `integration.ps1`: the squatter on `getsidsv` with no reply, two bytes, a whole
  packet with status 5, and a whole packet with status 0 and 256 bytes of `A`
  with no terminator. Identification in all four, client exit -1, -1, -1 and 0,
  and the last case prints exactly 256 `A` and nothing past them.
- `tests\regress.ps1 -Tool PsGetSid` against `PsGetsid64.exe`: 5 cases (help, bad
  switch, machine SID, `SYSTEM`, `S-1-5-32-544`) for Release x64 and Win32, 10 of
  10 identical.
- By hand against `PsGetsid64.exe`, because these print on stderr only and the
  regress lane needs stdout: `S-1-x`, an unknown account, a missing `@file` and
  an empty `@file`, x64 and Win32, stdout, stderr and exit identical. The build
  before this pass exited -1 where the original exits 1 for the two `@file`
  cases.
- Before and after on the rebuild through quietrun (11 cases): the same except
  the exe path in the usage line, the two `@file` exit codes above, and the real
  error in place of `The handle is invalid.` for `\\.`.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds.
