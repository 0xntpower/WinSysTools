# PsExec (Sysinternals PsExec v2.43, PsExec64.exe)

Source-accurate C++20 console reconstruction. Runs a program on a local or remote
computer. PsExec is the largest PsTool, so this reconstruction reproduces the full
command line and switch set and the LOCAL direct-execution path in full, and
reproduces the remote and local-service paths as a faithful client whose helper
binary and encrypted stdio protocol are out of scope, the same boundary PsKill
drew for its PSKLLSVC remote path.

- Original: `targets/sysinternals/PsExec64.exe` (x64, MSVC, static CRT, console,
  md5 db89ec570e6281934a5c5fcf7f4c8967)
- Rebuild: `src/PsExec/PsExec.cpp` plus `src/common/PsTools.h`, project
  `src/PsExec/PsExec.vcxproj` (console, v143, stdcpp20, Unicode, static CRT)
- Engine: IDA idalib MCP primary. The parser, the usage printer, the local-exec
  driver, and the main dispatch decompiled cleanly, so rea was not needed.

## What it does

```
Usage: psexec [\\computer[,computer2[,...] | @file]][-u user [-p psswd]][-n s][-r servicename][-h][-l][-s|-e][-x][-i [session]][-c [-f|-v]][-w directory][-d][-<priority>][-g n][-a n,n,...][-verbose] cmd [arguments]
```

With no computer the command runs on the local machine. With `\\computer`, a comma
list, `@file`, or `\\*` it runs on each target through the PSEXESVC service. The
local direct path builds the command line `"<app>" <args>` and launches it with the
caller token through `CreateProcessAsUserW`, or with alternate credentials through
`CreateProcessWithLogonW`. `-accepteula` and `-nobanner` are the standard
Sysinternals switches.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `main` 0x14001A670 | OS gate, banner, EULA, parse, hidden-password prompt, dispatch |
| `sub_140002980` | Banner printer, strips `-nobanner` |
| `sub_140002080` | EULA gate, strips `-accepteula`, stored flag or prompt |
| `sub_140014030` | Command-line parse into module globals |
| `sub_140017C20` | Usage, one line per call to the stdout printer |
| `sub_140012860` | Local direct exec, CreateProcessWithLogonW or CreateProcessAsUserW |
| `sub_140002F30` | Limited user token, CreateRestrictedToken plus Low integrity (`-l`) |
| `sub_140003720` | Group affinity, SetThreadGroupAffinity (`-g`) |
| `sub_140003690` | Background priority, SetPriorityClass plus NtSetInformationProcess |
| `sub_140003C90` | Print a Windows error, netmsg.dll for codes 2100 to 2999 |
| `sub_1400159A0` | Per-computer service exec, remote and local System or interactive |
| `sub_140003800` | ForEachComputer, iterate `\\computer`, comma list, `@file`, `\\*` |
| `sub_140002860` | printf to stdout, used for usage |
| `sub_140003D60` | printf to stderr, used for the result messages |
| `sub_140002DC0` | printf to stderr, used for the error messages |

### Dispatch, local direct against service

`main` computes a local-direct flag from four conditions recovered at 0x14001ACEC.
The local direct path runs when the target is the local machine AND none of `-h`,
`-s`, `-i`, `-x` are present AND the alternate user is not a service account AND
`CreateProcessWithLogonW` is available. Everything else routes to the per-computer
service callback through `ForEachComputer`.

This matters for the switch list. The local System account (`-s`), the interactive
desktop (`-i`), the secure desktop (`-x`), and the elevated token (`-h`) are not a
direct local `CreateProcess` in the original. They obtain the System, interactive,
or elevated token through the PSEXESVC service, so they sit on the
reproduced-not-exercised side here along with the remote path. The reconstruction
also routes `-c` to the service side, because the empirical behavior of `-c` on a
local target is the slow service connect, not a local launch.

### Local direct exec

`sub_140012860` builds the child command line as `"<app>" <args>` and creates the
process with `dwCreationFlags = priorityClass | 0x414`, where 0x414 is
`CREATE_SUSPENDED | CREATE_NEW_CONSOLE | CREATE_UNICODE_ENVIRONMENT`. With `-u` and
without `-l` it calls `CreateProcessWithLogonW(user, domain, password, profileFlag,
NULL, cmdLine, flags, NULL, cwd, si, pi)`, splitting the user on a backslash into
account and domain, with the profile flag `LOGON_WITH_PROFILE` unless `-e`.
Otherwise it opens its own token with `0xF01FF`, derives a limited token for `-l`,
and calls `CreateProcessAsUserW`.

After the suspended create it applies the priority (`SetPriorityClass` for the
background class), the affinity (`SetProcessAffinityMask`, or `SetThreadGroupAffinity`
for `-g`), resumes the thread, and then either prints the process id for `-d` or
waits and prints the exit code. The result messages go to stderr. The error path
prints `\rPsExec could not start %s:` to stderr followed by the FormatMessage
string, and returns the Win32 error as the exit code. A successful wait returns the child
exit code, and `-d` returns the process id.

### Priority table

The seven `-priority` names and their classes, recovered from 0x1400891F0 (names)
and 0x1400893F0 (values) on a 516-byte stride.

| Name | Class | Value |
|------|-------|-------|
| low | IDLE_PRIORITY_CLASS | 0x40 |
| belownormal | BELOW_NORMAL_PRIORITY_CLASS | 0x4000 |
| normal | NORMAL_PRIORITY_CLASS | 0x20 |
| abovenormal | ABOVE_NORMAL_PRIORITY_CLASS | 0x8000 |
| high | HIGH_PRIORITY_CLASS | 0x80 |
| realtime | REALTIME_PRIORITY_CLASS | 0x100 |
| background | PROCESS_MODE_BACKGROUND_BEGIN | 0x100000 |

`normal` is accepted though the usage does not list it. The affinity `-a n,n,...`
builds a mask with `mask |= 1 << n` for each number, matching the original.

### Output streams

Usage goes to stdout. The banner goes to stderr unless stdout is a pipe. The result
messages (`%s started with process ID %d.` and `%s exited with error code %d.`) and
the error messages go to stderr. All were confirmed byte-exact against captures from
the original. The banner matches `pstools::PrintBanner` with fields PsExec, 2.43,
`Execute processes remotely`, `Copyright (C) 2001-2023 Mark Russinovich`,
`Sysinternals - www.sysinternals.com`.

### Copy-flag validation

Recovered by comparison against the original rather than by trusting one decompiled
branch. `-f` or `-v` without `-c` prints usage. `-c -f -v` is accepted by the
original and routes to the copy path, so the reconstruction does not treat `-f` and
`-v` as mutually exclusive.

## Validation

Original and rebuild (x64 Release) run with the same arguments and `-nobanner`,
stdout and stderr compared, exit codes compared. Every launch targeted a child that
self-terminates or a detached child addressed by the id it reported, never a shared
name or a real session. The volatile process id was normalized before the message
compare. Only the local path was exercised, with harmless commands. The `-s`, `-i`,
and `-x` switches were confirmed to route to the service stub without launching
anything locally.

| Case | stdout | stderr | exit (orig/rebuild) |
|------|--------|--------|---------------------|
| no args, usage | byte-identical (md5 082ca07c...) | empty | -1 / -1 |
| bad switch `-zz` | byte-identical usage | empty | -1 / -1 |
| bad program | empty | byte-identical | 2 / 2 |
| banner, no `-nobanner` | empty | byte-identical | 0 / 0 |
| wait, `ping -n 1` | empty | byte-identical | 0 / 0 |
| nonzero child, ping bad host | empty | byte-identical | 1 / 1 |
| `-d` detached `ping` | empty | identical after id normalize | id / id |
| `-w` invalid dir | empty | byte-identical | 11 / 11 |
| `-w` valid temp dir, `-d` | empty | identical after id normalize | id / id |
| `-l -h` incompatible | empty | byte-identical specific message | -1 / -1 |
| `-p` without `-u` | byte-identical usage | empty | -1 / -1 |
| `-f` or `-v` without `-c` | byte-identical usage | empty | -1 / -1 |

Switch effects confirmed through the OS on the live child, identical between the two
binaries. `-low` yields priority class Idle, `-high` yields High, `-a 1` yields
processor affinity mask 2 (bit 1 from `1 << 1`). Sample outputs reproduced exactly:

```
PsExec could not start nosuchprog_zzz.exe:
The system cannot find the file specified.

ping exited with error code 0.

ping started with process ID <id>.

PsExec could not start ping:
The directory name is invalid.
```

The usage md5 matches between the original, the Release build, and the Debug build.
The `CREATE_NEW_CONSOLE` child means a `cmd /c echo` launched in this non-interactive
harness never terminates, and the original hangs on it the same way, so the
wait-path cases use a child that self-terminates (`ping -n 1`) and the detached
cases use `-d`. The child output itself lands in the new console and is not on the
redirected streams for either binary, so there is nothing to diff there.

## Build

VS 2022 Community MSBuild, v143, Debug and Release for x64 and Win32, all four
clean at the repo policy (`/W4 /WX /permissive-`). `tests\build-matrix.ps1 -Only
PsExec` builds all four.

```
MSBuild src\PsExec\PsExec.vcxproj /p:Configuration=Debug   /p:Platform=x64
MSBuild src\PsExec\PsExec.vcxproj /p:Configuration=Release /p:Platform=x64
```

## Unit layout

The reconstruction was split from one `PsExec.cpp` into a thin entry file plus
focused headers, one per concern, under `namespace psexec` with free functions and
globals marked `inline`. The HRC v1.1 style pass (`.clang-format`, Allman braces,
120 columns) ran afterward.

| File | Holds |
|------|-------|
| `PsExec.cpp` | banner and app constants, `main`, the top-level local-against-service flow |
| `PsExecCommon.h` | includes, recovered constants, the priority table, the `Options` record, the RAII `ScopedHandle`, and the `Widen` / `IsAllDigits` / `SplitUser` / `ParseAffinity` helpers |
| `Usage.h` | `PrintUsage`, the byte-identical help block (sub_140017C20) |
| `CommandLine.h` | `ParseCommandLine` (sub_140014030) |
| `LocalExec.h` | `CreateLimitedUserToken`, `ApplyAndResume`, `RunLocal` (sub_140012860) |
| `ServiceExec.h` | `RunViaService`, the PSEXESVC client stub (sub_1400159A0) |

The split is behavior-preserving code motion. Both x64 configs rebuild clean
afterward (the only diagnostic is the expected `/Ob3` override), and the
`-nobanner -?` help output stays byte-identical between the original and the Release
rebuild (md5 082ca07c, stderr empty on both, exit -1 on both), confirming the move
changed no behavior.

## Shared framework reuse

PsExec reuses `src/common/PsTools.h` (read-only) for `PrintBanner`, `StripFlag`,
`AcceptEula`, `PrintSystemError`, `LocalComputerName`, `PromptHiddenPassword`,
`RemoteConnect`, `RemoteDisconnect`, and `ForEachComputer`. It parses its own command
line rather than the shared `ParseCommandLine`, because the PsExec grammar is a large
switch set followed by a command and its argument tail, not the single target plus
account that the shared parser handles.

## Scope

### Implemented and validated (local direct path)

Full argument parsing and the whole switch set. Local execution with `CreateProcess`,
covering `-u` and `-p` alternate credentials through `CreateProcessWithLogonW`, `-e`
profile, `-l` limited user through `CreateRestrictedToken` plus Low integrity, `-d`
detached with the process id as the exit code, `-w` working directory, the seven
priority switches, `-a` affinity, `-g` processor group, and the usage and error
paths. The validated cases above cover the harmless local cases end to end.

### Reproduced but not exercised

The per-computer service path (remote targets, and local `-s`, `-i`, `-x`, `-h`, `-c`)
is reproduced as a faithful client. `RunViaService` connects to the target IPC$ with
the alternate credentials and reports the recovered structure, naming the PSEXESVC
service default and the `-r` override. The named-pipe stdio protocol, the password
encryption through a `\admin$\PSEXEC-*.key` file, and the service create, start, and
delete lifecycle were read from the decompile at 0x1400159A0 but are not driven,
because the path cannot run without the helper binary.

### Out of scope

The PSEXESVC.EXE helper binary and its auto-deploy to `\\computer\ADMIN$` are not
built, the same boundary PsKill drew for PSKLLSVC. Without the helper the service
path has no server side to talk to, so the full encrypted named-pipe stdio protocol
is left unreproduced.

## Deviations

1. **Service helper.** The original deploys a bundled PSEXESVC.EXE to the target
   ADMIN$, creates and starts the service through the SCM, and drives the child over
   an encrypted named pipe. That helper binary is out of scope, so the rebuild
   reproduces the client structure and the recovered naming and reports the gap
   cleanly rather than deploying the service. Validated locally only.
2. **Local System and interactive.** `-s`, `-i`, and `-x` go through the service in
   the original to obtain the System or interactive token. The reconstruction routes
   them to the same reproduced-not-exercised service path rather than inventing a
   direct local token path the original does not have. This keeps the local run safe,
   the switches never affect a real session.
3. **Argument tail.** Superseded on 2026-11-22. The tail is now sliced from the raw
   command line as the original does (S-L48), so quoted inner arguments reach the
   child unchanged. The argv join remains only as a fallback, see the fix pass below.
4. **Background priority.** `-background` is applied with `SetPriorityClass` and the
   `PROCESS_MODE_BACKGROUND_BEGIN` flag, the documented path, rather than the
   original's `SetPriorityClass(IDLE)` followed by two `NtSetInformationProcess`
   calls. The observable priority outcome is the same.
5. **Length caps.** The original caps the password and user at 256 characters and the
   command, arguments, and working directory at 0x8000. The rebuild keeps full
   fidelity through `std::string` instead, as the reconstruction guide allows.
6. **OS version gate.** The original's Windows XP or higher check is dropped as always
   true on supported systems.
7. **Error-message flags.** Superseded on 2026-11-22. `pstools::PrintSystemError`
   now passes `FORMAT_MESSAGE_IGNORE_INSERTS` as the original does.

## Note on scope

Built from `sysinternals.sln`.

## Review fix pass (2026-11-22)

Changes, each with its review row:

- **`-u` with `-l` (S-M10).** The local path restricts the caller's own token
  for `-l`, so `-u` was dropped and the program ran as the caller, with
  Administrators deny-only and Low integrity. The original does the same
  silently. The rebuild now refuses the pair before any launch with
  `Run as a different user and limited user options are not compatible.` on
  stderr and exit -1, in the style of the original's `-l -h` message. This was
  listed as a known limitation (D-M13) and is now fixed.
- **Limited token checks (S-L5).** `OpenProcessToken` is checked (a failure
  prints `PsExec could not start <app>:` and the error), and a failed
  `ConvertStringSidToSidW` or `SetTokenInformation(TokenIntegrityLevel)` now
  returns no token, so `-l` prints `PsExec could not create a limited user
  token:` instead of running the program at the caller's integrity. The header
  comment no longer claims the DACL grant the rebuild does not make.
- **Argument tail (S-L48).** Ghidra (rea) on `sub_140014030` shows the original
  takes the tail from `GetCommandLineW()`: it finds each argv entry up to and
  including the command in turn, skips one closing quote and one space, and keeps
  the rest verbatim. `RawArgumentTail` does the same, so `psexec app "a b" c`
  hands the child `"a b" c` where the rebuild used to join `a b c`. When a token
  is not found, or the tail has no exact ANSI form, the old argv join is the
  fallback.
- **Exit code of the target loop (F0b-5).** Ghidra on `main` (0x14001A670) shows
  the original returns the result of the shared loop `sub_140003800`. The
  rebuild ignored it and returned the last remote code, so an `@file` that could
  not be opened exited 0. Now one computer returns its per-computer result and a
  list returns 0 or 1, with 1 for a missing or empty `@file`, as the original.
- **Secrets (S-M22).** The `-p` copy in `Options` and the widened password
  passed to `CreateProcessWithLogonW` are wiped on exit.
- **Handles (B-L3).** `ScopedHandle` is gone in favour of `rews::UniqueHandle`.
- **Entry point (B-M5).** `main` became `AnsiMain` behind a `wmain` that calls
  `rews::RunAnsiMain`.
- **Banner comment (D-M9).** The comment no longer claims the banner is
  byte-identical to the original's.

### Exit codes

`Eula declined.` returns 1 and a usage or parse error returns -1. The local
direct path returns the child's exit code, the process id with `-d`, or the
Win32 error when the launch fails. The service path returns the per-computer
result for one computer. For a list (`@file`, `\\*`, a comma list) it returns 0
when every computer succeeded and 1 otherwise, including an `@file` that cannot
be opened or names no computer. Where some computers succeed and some fail, the
original returns 0 because one succeeded, and the rebuild returns 1 on purpose
(1B-L4, the shared fold in `PsTools.h`, a deliberate deviation). An `@file` line
is read whole whatever its length.

### Deliberate deviations (2026-11-22)

1. **`-u` with `-l` refused** (S-M10 above).
2. **Limited token fails closed.** Where the original ignores a failed
   integrity drop and runs the program anyway, the rebuild stops.
3. **Limited token DACL.** The original also copies the token's DACL, adds an
   allow ACE for the token user, writes it back with `SetSecurityInfo` and sets it
   as `TokenDefaultDacl` (rea on `sub_140002F30`). The rebuild does not, so
   objects the limited child creates get the token's existing default DACL.
   Recorded, not changed in this pass.
4. **Partial list failure exits 1** (Exit codes above).
5. **Unrepresentable arguments.** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1 (B-M5). The original
   is a Unicode program, so it would pass such an argument through.

### Validation (2026-11-22)

No process was launched in this pass. The local launch uses
`CREATE_NEW_CONSOLE`, and a new console can be handed to Windows Terminal on the
user's desktop even from quietrun's hidden desktop, so the launch cases of the
2026-11-18 table were not re-run.

- `tests\build-matrix.ps1 -Only PsExec`: 4 of 4 clean, `check-hardening` 4
  binaries clean.
- `tests\run-tests.ps1 -Only PsExecTests`: Debug and Release for Win32 and x64
  and Asan x64 pass, Analyze x64 builds clean. The raw tail on synthetic command
  lines (stripped `-accepteula` and `-nobanner`, a quoted command, doubled
  spaces, an empty tail, a missing token), the exact narrowing refusing a
  fullwidth quote, seven rejected and two accepted argument lists, and the
  limited token built from the test's own token read back at Low integrity with
  Administrators deny-only.
- `tests\regress.ps1 -Tool PsExec` against `PsExec64.exe`: 5 usage cases for
  Release x64 and Win32, 10 of 10 identical.
- By hand against `PsExec64.exe` (stderr only, request G7 R3): `-l -h`, a missing
  `@file` and an empty `@file`, x64 and Win32, stdout, stderr and exit
  identical. The build before this pass exited 0 for the two `@file` cases where
  the original exits 1.
- Before and after on the rebuild through quietrun (9 cases): identical except
  those two exit codes. `-u x -p y -l cmd` now stops with the message above and
  exit -1. It was not run on the old build, which would have launched `cmd`.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds. The banner field list under Output streams names the original's copyright and company lines, which the rebuild no longer prints.
