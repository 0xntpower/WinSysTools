# PsSuspend (Sysinternals pssuspend64.exe v1.08)

Source-accurate C++20 console reconstruction. Suspends or resumes a process by
PID or name, on the local machine or a remote one, with the shared PsTools
command-line front end. Reuses `src/common/PsTools.h` read only.

- Original: `targets/sysinternals/pssuspend64.exe` (x64, MSVC, static CRT, console)
- Rebuild: `src/PsSuspend/PsSuspend.cpp` (banner and `main`) with the units
  `CommandLine.h`, `SuspendEngine.h`, and `Report.h` beside it, plus
  `src/common/PsTools.h`, project `src/PsSuspend/PsSuspend.vcxproj` (console, v143,
  stdcpp20, Unicode, static CRT)
- Engine: IDA idalib MCP primary. The logic decompiled cleanly, so rea was not
  needed.

## What it does

```
Usage: pssuspend [-r] [\\RemoteComputer [-u Username [-p Password]]] <process Id or name>
```

Default action is suspend. `-r` resumes instead. The process can be named by its
numeric PID or by image name. A name acts on every matching process. With
`\\computer` the work runs on a remote machine through the PsSuspend helper
service, with `-u` and `-p` supplying alternate credentials. `-accepteula` and
`-nobanner` are the standard Sysinternals switches.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `main` 0x140005B30 | OS gate, parse, choose local or remote, report the result |
| `sub_140003490` | Front end driver, run first: version info, banner, EULA |
| `sub_1400029D0` | Strip `-nobanner`, select stdout or stderr, print the banner |
| `sub_140002C80` | Short banner from the five version-resource fields |
| `sub_140001B80` / `sub_1400020D0` / `sub_1400022F0` | EULA satisfied check, strip `-accepteula`, prompt or dialog, write the flag |
| `sub_140004FD0` | Parse PsSuspend's own grammar (`-r`, `\\computer`, `-u`, `-p`, PID or name) |
| `sub_140005960` | Usage |
| `sub_1400045F0` | Local worker: enable SeDebugPrivilege, resolve ntdll, enumerate, act |
| `sub_1400048D0` | Act on one process: OpenProcess 0x800 then NtSuspendProcess or NtResumeProcess |
| `sub_1400052B0` | Remote worker over the PSSPNDSVC service and its named pipe |
| `sub_1400036F0` | Remote banner, EULA, credentialed connect, service deploy and start |
| `sub_140003D40` | Remote service stop and delete |
| `sub_140003180` | Enable one privilege (OpenProcessToken, AdjustTokenPrivileges) |
| `sub_1400035C0` | Print a Windows error, netmsg.dll for codes 2100 to 2483 |
| `sub_140001800` | printf to stdout, the wrapper every message goes through |

### Front end and the shared PsTools framework

The banner and EULA run before the OS check and the parse, driven from
`sub_140003490`. `sub_1400029D0` removes `-nobanner` from argv, then prints the
five-field banner in the format `\n%s v%s - %s\n%s\n%s\n\n` to stdout when stdout
is a pipe and to stderr otherwise. `sub_1400020D0` removes `-accepteula`, checks
the stored flag or prompts, and writes
`HKCU\Software\Sysinternals\PsSuspend\EulaAccepted`. A decline writes
`Eula declined.` to stderr and exits 1. This is the same front end recovered from
PsGetsid, so `src/common/PsTools.h` supplies all of it (`StripFlag`,
`PrintBanner`, `AcceptEula`, `PrintSystemError`, `LocalComputerName`,
`PromptHiddenPassword`, `RemoteConnect`, `RemoteDisconnect`).

### Argument grammar

PsSuspend has its own grammar, narrower than `pstools::ParseCommandLine`, so the
parser here mirrors `sub_140004FD0` directly rather than calling the shared one.
A leading `-` or `/` marks a switch: `r` resumes, `u` takes the next argument as
the user, `p` takes the next as the password. A `\\` token names the computer. An
all-digit token is a PID. Anything else is a process name. Validation requires a
process, requires a computer when `-u` is present, and requires `-u` when `-p` is
present. A failure prints the usage and exits with -1. The default suspend flag
byte is 1 in the image data, confirmed by reading `byte_140043190`.

### Local suspend and resume

`sub_1400045F0` enables `SeDebugPrivilege`, then resolves `NtSuspendProcess`,
`NtResumeProcess`, `NtSuspendThread`, `NtResumeThread`, and
`NtQuerySystemInformation` from ntdll by `GetModuleHandleA` plus
`GetProcAddress`. For a name it walks the `NtQuerySystemInformation` process list
and matches the image name against the target up to a `.` or the end, so
`notepad` matches `notepad.exe`. For a PID it finds the matching entry. Each hit
goes to `sub_1400048D0`, which opens the process with `PROCESS_SUSPEND_RESUME`
(0x800) and calls `NtSuspendProcess` or `NtResumeProcess` on the handle. The
count of affected processes is returned, and the final line reads
`Process X suspended.`, `Process X resumed.`, or
`N processes named X suspended.` for a multi-match. A failure prints
`Unable to suspend process X:` and then `Process does not exist.` for error 87 or
the formatted system error otherwise.

When `NtSuspendProcess` is absent the original falls back to a thread-by-thread
walk with `NtOpenThread` plus `NtSuspendThread`. That branch exists for very old
NT releases that predate `NtSuspendProcess` and never runs on Windows XP or
later, where the call is always present.

### Remote suspend and resume

`sub_1400052B0` deploys the bundled `PSSPNDSVC.EXE` to the remote `ADMIN$`, starts
it through the service control manager, then opens `\\computer\pipe\psspndsvc`.
It sends a 276-byte request and reads a 276-byte response:

| Offset | Field |
|--------|-------|
| 0x000 | suspend flag |
| 0x001 | by-name flag |
| 0x002 | process name, up to 260 bytes |
| 0x108 | PID |
| 0x10C | status returned by the service |
| 0x110 | affected-process count returned |

It prints `Connecting with PsSuspend service on %s...`, then
`Suspending process %d on %s...`, and on success the main summary line
`Process %s %s on %s.` A status of 87 from the service yields
`Process %s does not exist on %s.`

## Validation

Original and rebuild (x64 Release) run with the same arguments and `-nobanner`,
each acting on its own throwaway dummy process that the harness spawned and owns.
stdout, stderr, and exit code were compared, with the PID or the unique dummy
name normalized out. No real system, service, or user process was touched.

A heartbeat dummy proved the state change directly. It appended a line every
150 ms. The rebuild suspended it by PID, the line count stopped growing, the
rebuild resumed it, and the count grew again. The dummy was then killed.

| Case | stdout | stderr | exit |
|------|--------|--------|------|
| suspend by PID | identical | identical | 0 / 0 |
| resume by PID (`-r`) | identical | identical | 0 / 0 |
| suspend by name | identical | identical | 0 / 0 |
| resume by name (`-r`) | identical | identical | 0 / 0 |
| multi-match by name (4 of a kind) | identical | identical | 0 / 0 |
| nonexistent PID | identical | identical | -1 / -1 |
| bad argument (`-z`) | identical | identical | -1 / -1 |
| no arguments | identical | identical | -1 / -1 |
| banner, no `-nobanner` | identical | identical | -1 / -1 |

Sample outputs reproduced exactly:

```
Process 296492 suspended.

4 processes named psdum2 suspended.

Unable to suspend process 999999:
Process does not exist.
```

The remote client path was exercised locally against a host with no service. The
rebuild printed the `Connecting with PsSuspend service on NOSUCHHOST123...` line,
then the service-communication error to stdout and the formatted network error to
stderr, and exited -1. The wording and the streams match the client half of
`sub_1400052B0`.

## Build

VS 2022 Community MSBuild, v143, Debug and Release for x64 and Win32, all four
clean at the repo policy (`/W4 /WX /permissive-`, no CRT deprecation opt-out since
2026-11-22). `tests\build-matrix.ps1 -Only PsSuspend` builds all four.

```
MSBuild src\PsSuspend\PsSuspend.vcxproj /p:Configuration=Release /p:Platform=x64
MSBuild src\PsSuspend\PsSuspend.vcxproj /p:Configuration=Release /p:Platform=Win32
```

## Local additions

`src/common/PsTools.h` is read only and does not carry these, so they live in the
units beside `PsSuspend.cpp`: the argument parser and `Options` in `CommandLine.h`,
then `EnablePrivilege` for `SeDebugPrivilege` (mirrors `sub_140003180`),
`ResolveNtProc` for the ntdll lookups, `ClearLine` (mirrors `sub_140003100`), and
the `SuspendPacket` layout in `SuspendEngine.h`. The summary lines are in
`Report.h`.

## Unit layout

`PsSuspend.cpp` was split into units with the HRC style pass, matching the
`PsService` and `PsPing` refactors. Behaviour is unchanged, the move was code
motion with formatting only.

- `PsSuspend.cpp` -- banner and app constants, `main`, the local-or-remote flow
- `CommandLine.h` -- `Options`, `AllDigits`, `Parse`, `PrintUsage` (`sub_140004FD0`)
- `SuspendEngine.h` -- `EnablePrivilege`, `ResolveNtProc`, `ActOnPid`,
  `NameMatches`, `LocalAct`, `SuspendPacket`, `PrintRemoteError`, `RemoteAct`, and
  `ClearLine` (`sub_1400045F0`, `sub_1400048D0`, `sub_140003180`, `sub_1400052B0`)
- `Report.h` -- `ReportLocalSuccess`, `ReportLocalFailure`, `ReportRemoteSuccess`

Moved code lives in `namespace pssuspend` with free functions `inline`. Formatted
with the repo `.clang-format` (HRC Allman, 120 columns). Both x64 configs rebuilt
clean, the Release `D9025 /Ob2 with /Ob3` note aside.

Re-validated read only: `pssuspend64.exe -nobanner -?` and the rebuilt
`PsSuspend.exe -nobanner -?` print byte-identical help (477 bytes, matching
SHA-256), on stdout and stderr, with the same exit. No process was suspended or
resumed.

## Deviations

1. **Remote service auto-deploy**. The original copies `PSSPNDSVC.EXE` to the
   remote `ADMIN$` and runs it through the service control manager before talking
   to its pipe, and removes it afterward. That helper binary is out of scope, the
   same call made for PsGetsid's GETSIDSV helper. The rebuild reproduces the
   faithful client half, the 276-byte request and response and every message and
   error path, and leaves the service lifecycle unreproduced. Remote validation
   was local only, as allowed.
2. **Legacy thread-walk fallback**. The original suspends thread by thread when
   `NtSuspendProcess` is absent. That branch is dead on Windows XP and later,
   where the call always exists, so the rebuild carries only the
   `NtSuspendProcess` and `NtResumeProcess` path.
3. **OS version gate**. The original's "Windows XP or higher" check is dropped as
   always true on supported systems.
4. **Name enumeration source**. The rebuild enumerates with
   `CreateToolhelp32Snapshot` rather than
   `NtQuerySystemInformation(SystemProcessInformation)`. The match rule, the
   per-process action, and the count are the same.
5. **PID lookup**. The rebuild opens the PID directly rather than first locating
   it in the process list. A nonexistent PID yields error 87 and the same
   `Process does not exist.` line either way.
6. **Banner source**. The banner fields and version are fixed constants rather
   than read from a version resource at run time. The output is identical.
7. **Numeric parse**. `std::from_chars` replaces the original `atoi`. Both agree
   on a valid numeric PID.

## Note on scope

Built from `sysinternals.sln`.

## Helper pipe opened at identification level (2026-11-22)

The client for the helper pipe, which the recreation never installs, now opens it with `pstools::kHelperPipeFlags` (`SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION`). Before, whoever created the pipe first received an impersonation token for the caller, usually an elevated admin. The error path when no helper is present is unchanged. That change was checked with the squatter on `\\.\pipe\pskllsvc` against PsKill, which shares the constant, not against this tool: flags 0 hand it an Impersonation token, the new flags and the rebuilt `pskill \\. ...` hand it Identification only. PsSuspend itself was first run against a squatter on `\\.\pipe\psspndsvc` in the 2026-11-22 fix pass below (Identification in every case). A squatter can still forge a whole reply, and a short one is review item S-M24, fixed below.

## Review fix pass (2026-11-22)

Changes, each with its review row:

- **Helper replies (S-M24, T-M10).** The answer is read into its own packet and
  must be exactly 276 bytes, read through `ByteReader`. A short reply takes the
  "Error communicating ... The process may not have been suspended:" path with
  `ERROR_INVALID_DATA`. Before, a two-byte reply from a squatter on
  `\\.\pipe\psspndsvc` left the request's zero status in place and the old build
  printed `Process 999999 on . suspended.` and exited 0.
- **Alternate credentials (S-L15).** With `-u`, a failed `\\computer\IPC$`
  connect ends the run.
- **CRT deprecation sites (B-M2).** The one `strncpy` became `strncpy_s` with
  `_TRUNCATE`. The packet is zeroed first, so the bytes sent are the same. The
  `RewsCrtDeprecated` opt-out is gone from the project.
- **Console line clear (C-L8).** `ClearLine` is one `printf` per call.
- **Handles and secrets (B-L3 class, S-M22 class).** The token, the process
  handle, the toolhelp snapshot and the pipe are owned by `rews::UniqueHandle`
  and `rews::UniqueFile`, and the `-p` copy in `Options` is wiped on exit.
- **Entry point (B-M5).** `main` became `AnsiMain` behind a `wmain` that calls
  `rews::RunAnsiMain`.
- **Banner comment (D-M9).** Now says the last two banner slots carry the
  recreation credit.

### Deliberate deviations (2026-11-22)

1. **Failed alternate-credential connect.** IDA on `pssuspend64.exe`
   `sub_140003F20` (the deploy helper shared with PsKill) shows the
   `WNetAddConnection2A` result only sets a flag, and the deploy carries on as the
   caller. The rebuild prints `Couldn't access <computer>:` (the original's own
   text for an unreachable target) and the connect error on stderr, and exits -1.
2. **Short helper replies.** A reply shorter than the packet is a failure. The
   original accepts any length.
3. **Unrepresentable arguments.** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1 (B-M5).

### Validation (2026-11-22)

- `tests\build-matrix.ps1 -Only PsSuspend`: 4 of 4 clean with no opt-out,
  `check-hardening` 4 binaries clean.
- `tests\run-tests.ps1 -Only PsSuspendTests`: Debug and Release for Win32 and
  x64 and Asan x64 pass, Analyze x64 builds clean. The unit tests cover the reply
  parser at 0, 2, 4, 0x10C, 0x113, 0x114 and 0x115 bytes on `GuardedBuffer`, the
  name match, and a suspend and resume of a child of the test with its thread
  suspend count read back (1, then 0).
- `integration.ps1`: the squatter on `psspndsvc` with no reply, two bytes, a
  whole packet with status 87 and one with status 0. Identification in all four,
  client exit -1, -1, -1 and 0.
- `tests\regress.ps1 -Tool PsSuspend` against `pssuspend64.exe`: 7 cases (usage,
  help, bad switch, missing PID for suspend and resume, missing name, `-p`
  without `-u`) for Release x64 and Win32, 14 of 14 identical.
- Before and after on the rebuild through quietrun (the same cases plus
  `\\. 999999`, x64 and Win32): byte-identical.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds.
