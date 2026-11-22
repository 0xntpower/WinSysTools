# PsPasswd

Source-accurate C++20 console reconstruction of Sysinternals `pspasswd64.exe`
v1.25 (Unicode, x64). PsPasswd changes the password of a local or domain account
on the local computer or on one or more remote computers.

Reconstruction lives in `src/PsPasswd/`. The shared PsTools front end in
`src/common/PsTools.h` is reused read-only for the banner, EULA gate, target
iteration, alternate credentials, system-error reporting, local identity, and the
hidden password prompt.

## Engines

- IDA idalib MCP (primary) on `targets/sysinternals/pspasswd64.exe`.
- rea / Ghidra (cross-check) on the core worker, snapshot at
  `analysis/snapshots/pspasswd.snap`. Both engines agree on the core logic.

## Function map

| Address | Role |
|---------|------|
| `sub_140004440` (`main`) | banner and EULA driver, OS gate, parse, prompt, iterate |
| `sub_140003420` | banner print plus EULA gate, strips `-nobanner` and `-accepteula` |
| `sub_140003360` | OS gate, VerifyVersionInfo for Windows XP (5.1) or higher |
| `sub_140003EB0` | command-line parse |
| `sub_140004200` | usage |
| `sub_140002FB0` | ForEachComputer (target iteration) |
| `sub_140003D90` | per-computer worker, connect then change then report |
| `sub_140003AB0` | change one password, NetUserGetInfo and NetUserSetInfo level 1 (the rebuild uses level 1003 since 2026-11-22) |
| `sub_140003680` | remote connect, WNetAddConnection2W to `\\computer\IPC$` |
| `sub_140002F30` | clear the console line |

## What it does

The core worker reads the account with `NetUserGetInfo` at level 1 (USER_INFO_1),
overwrites only the `usri1_password` field at offset 8, and writes the whole
record back with `NetUserSetInfo` at level 1. Reading and writing the full record
keeps every other account setting unchanged. Both IDA and rea show the same three
calls and the same single-field overwrite.

A domain account is one whose name carries a backslash, like `DOMAIN\user`. For
that form the worker splits the name, finds a domain controller with
`NetGetAnyDCName`, and targets the returned server rather than a named computer.
A local account targets `\\computer` built from the computer name.

An omitted new password applies an empty password. The original defaults the new
password pointer to an empty string, and so does the reconstruction. A blank new
password and an omitted one behave the same way.

The task brief named level 1003 for the setinfo call. The binary does not use
1003. It reads USER_INFO_1 and writes it back at level 1, confirmed by both
engines. The reconstruction followed the binary until 2026-11-22, when it moved
to a single level 1003 call (S-L47, see Deviations).

## Switches and grammar

```
pspasswd [\\computer[,...] | @file] [-u user [-p psswd]] Account [NewPassword]
pspasswd <Domain\Account> [NewPassword]
```

- `\\computer` targets one computer. A comma list, `@file`, or `\\*` (every
  server in the domain or workgroup) are handled by the shared iterator.
- `-u user` supplies alternate credentials and needs a computer target.
- `-p psswd` supplies the password for `-u`. Omitting it prompts for a hidden one.
- `-nobanner` and `-accepteula` are removed before parse by the banner driver.
- The first bare argument is the account. The argument right after it, if present,
  is the new password, taken verbatim whatever its leading character.

Two consequences of the grammar worth knowing (I-8):

- `\\*` runs the change on every server the domain or workgroup browse list
  returns, and with `-u` and `-p` it opens an `IPC$` session with those credentials
  to each of them, so the credentials reach every listed host.
- An omitted new password sets an empty password. There is no prompt for it.

Validation that rejects to usage, matching the original:

1. An account is required.
2. `-u` requires a computer target.
3. `-p` requires `-u`.
4. A domain account cannot be combined with a computer target or with `-u`.

## Streams and exit codes

- Banner to stderr, or stdout when stdout is a pipe (shared PrintBanner).
- Usage to stdout.
- Progress (`Changing password for ...`) and the clear-line erase to stderr.
- Success (`Password successfully changed.`) to stdout.
- Error (`Error changing password:` plus the system message) to stderr.

Exit codes: EULA declined 1, OS gate failure -1, usage -1, change success 0,
change failure -1 for one computer. A list (`@file`, `\\*`, a comma list) returns
0 when every computer succeeded and 1 otherwise, including an `@file` that cannot
be opened or names no computer, which are the original's codes (F0b, IDA on
`sub_140002FB0`). Where some computers succeed and some fail, the original
returns 0 because one succeeded, and the rebuild returns 1 on purpose (1B-L4, the
shared fold in `PsTools.h`, a deliberate deviation). An `@file` line is read whole
whatever its length, where the original's `fgetws` overruns its stack buffer on
a long line (F0b-4).

## Build

VS 2022 Community MSBuild, v143, stdcpp20, Unicode, static CRT, Console. Links
`advapi32`, `netapi32`, `mpr`. Debug and Release for x64 and Win32 all build clean
at the repo policy (`/W4 /WX /permissive-`).

## Validation (usage and error paths only)

This validation covers the usage text and the error paths. No password was
changed. Compared the reconstruction against the original with stdout, stderr, and exit
code captured on separate streams. All four safe paths match byte for byte.

| Case | Arguments | stdout | stderr | exit |
|------|-----------|--------|--------|------|
| usage | `-nobanner /?` | match | match | -1 both |
| bad switch | `-nobanner -z someacct` | match | match | -1 both |
| extra positional | `-nobanner acct newpass extra` | match | match | -1 both |
| nonexistent account | `-nobanner -accepteula rews_nonexistent_zzz987` | match | match | -1 both |

The nonexistent-account run exercises the change entry point. `NetUserGetInfo`
fails with "The user name could not be found." before any write, so no account is
touched. The progress line, the clear-line erase, the error header, and the
system message are identical to the original down to the byte (120 bytes on
stderr, empty stdout, exit -1).

### Paths exercised

- Banner, EULA gate, OS gate, parse, usage, and the per-computer report path were
  run against the live binaries and matched.
- The read branch of the change path (NetUserGetInfo) was run through the
  nonexistent-account case and matched.
- The write branch (NetUserSetInfo) was reproduced from the IDA decompile and
  cross-checked with rea. It was not run live.

### Why the live change was not run

A faithful change test needs a throwaway local account created and later deleted
under elevation. This session is not elevated, so creating that account with
`NetUserAdd` is not available, and the task forbids touching any real account.
Following the task fallback, only the safe parsing and error paths were run live,
and the write path was reproduced from code inspection. No account was created,
changed, or deleted.

## Deviations

1. **Password set through level 1003 (S-L47, 2026-11-22).** The original reads
   the whole account with `NetUserGetInfo` level 1 and writes it back with
   `NetUserSetInfo` level 1. That rewrites every field it read, so a flag another
   admin changed in between is lost, and it needs the right to write the whole
   record, which a helpdesk delegation that covers only password reset does not
   grant. The rebuild sets the password alone with `USER_INFO_1003`. A missing
   account fails the same way, `NERR_UserNotFound` and the same message.
2. **Failed alternate-credential connect (S-L15, 2026-11-22).** The original's
   `sub_140003D90` keeps the `WNetAddConnection2W` result in a register, ignores
   it, and changes the password as the caller. The rebuild ends that computer with
   `Error changing password:` and the connect error, for example
   `The network name cannot be found.`.
3. **Session closed on failure (S-L2, 2026-11-22).** The original returns from a
   failed change without the disconnect, so the credentialed `IPC$` session
   outlives the process. The rebuild closes it on every path.
4. **Partial list failure exits 1** (Streams and exit codes above).
5. **Unrepresentable arguments (B-M5, 2026-11-22).** An argument the ANSI code
   page cannot hold exactly is refused with one line on stderr and exit 1. The
   original is a Unicode program and would pass it through.
6. **Banner.** Lines two and three carry the recreation credit, see below.

## Review fix pass (2026-11-22)

Changes, each with its review row: S-L47, S-L15 and S-L2 as Deviations 1 to 3,
the list exit codes (a failed list form exits 1 again, as the original, where the
first F0b mapping gave -1), the passwords wiped on exit (`-p`, the new password
and its widened copy, S-M22), `ClearLine` in one `fprintf` (C-L8), `main` as
`AnsiMain` behind `wmain` (B-M5), the 3B banner comment (D-M9), the I-8 notes in
Switches and grammar, and the validation heading (D-H2).

Validation, still usage and error paths only:

- `tests\build-matrix.ps1 -Only PsPasswd`: 4 of 4 clean, `check-hardening` 4
  binaries clean.
- `tests\run-tests.ps1 -Only PsPasswdTests`: Debug and Release for Win32 and x64
  and Asan x64 pass, Analyze x64 builds clean. The test compiles `PsPasswd.cpp`
  with its `wmain` renamed: nine rejected and six accepted argument lists (a new
  password that starts with a dash, an omitted one, a comma list with
  credentials, `\\*`, `@file`, a domain account), and `ChangePassword` on an
  account that does not exist returning `NERR_UserNotFound`.
- `tests\regress.ps1 -Tool PsPasswd` against `pspasswd64.exe`: 6 usage cases for
  Release x64 and Win32, 12 of 12 identical.
- By hand against `pspasswd64.exe` through quietrun, x64 and Win32: the six
  usage cases plus an account that does not exist, a domain with no controller,
  a missing `@file` and an empty `@file`. Stdout, stderr and exit identical in
  all ten. Before this pass the two `@file` cases exited -1 where the original
  exits 1.
- The connect failure: `\\rews-no-such-host-7d1f -u rews-x -p y` with a missing
  account. The old build went on to the change as the caller and printed
  `The RPC server is unavailable.`, the new one stops at the connect with
  `The network name cannot be found.`. Exit -1 both. No host by that name exists,
  and the credentials are invented.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds.
