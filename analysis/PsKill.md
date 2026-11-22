# PsKill (Sysinternals pskill64.exe v1.17)

Source-accurate C++20 console reconstruction. Terminates a process by PID or by
name, on the local machine or on a remote computer, with an optional whole-tree
kill. Reuses the shared PsTools command-line front end for the banner, the EULA
gate, alternate credentials, the error printer, the local computer name, and the
hidden password prompt.

- Original: `targets/sysinternals/pskill64.exe` (x64, MSVC, static CRT, console)
- Rebuild: `src/PsKill/PsKill.cpp` plus `src/common/PsTools.h`, project
  `src/PsKill/PsKill.vcxproj` (console, v143, stdcpp20, Unicode, static CRT)
- Engine: IDA idalib MCP primary. The logic decompiled cleanly, so rea was not
  needed.

## What it does

```
Usage: pskill [-t] [\\computer [-u username [-p password]]] <process ID | name>
     -t    Kill the process and its descendants.
     -u    Specifies optional user name for login to remote computer.
     -p    Specifies optional password for user name.
     -nobanner Do not display the startup banner and copyright message.
```

A single target is required, given either as a numeric PID or as a process name.
A name matches case-insensitively as a prefix followed by a dot or the end of the
name, so `notepad` matches `notepad.exe`. With `-t` the whole descendant tree is
killed as well. With `\\computer` the kill runs on a remote host through the
PsKill helper service, and `-u` plus `-p` supply alternate credentials for it.
`-accepteula` and `-nobanner` are the standard Sysinternals switches.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `main` 0x1400053E0 | OS gate, parse, prompt password, local name, run local or remote |
| `sub_140003490` | Banner plus EULA driver, run before parsing, declines exit 1 |
| `sub_1400029D0` | Banner printer, strips `-nobanner` from argv |
| `sub_1400020D0` | EULA gate, strips `-accepteula`, prompt or stored flag |
| `sub_140004B20` | PsKill command-line parse |
| `sub_140005220` | Usage |
| `sub_1400046A0` | Local kill driver, by name or by PID, optional tree walk |
| `sub_140004A10` | Kill one PID with OpenProcess plus TerminateProcess |
| `sub_1400045F0` | Process snapshot via NtQuerySystemInformation class 5 |
| `sub_140003180` | Enable a named privilege, used for SeDebugPrivilege |
| `sub_140004E00` | Remote kill through the PSKLLSVC named-pipe service |
| `sub_140003100` | Clear the current console line on stderr |
| `sub_1400035C0` | Print a Windows error code, netmsg.dll for codes 2100 to 2999 |
| `sub_140001800` | printf to stdout, used for all result messages and usage |

### Local kill

`sub_140004A10` opens the target with `PROCESS_TERMINATE | SYNCHRONIZE`
(`0x100001`), calls `WaitForSingleObject(h, 0)`, and only terminates when the
wait returns `WAIT_TIMEOUT`, which means the process is still running. A process
that has already signalled yields code 758 rather than a kill. The terminate exit
code is 1. A missing PID surfaces as `ERROR_INVALID_PARAMETER` (87) from
OpenProcess, which main turns into `Process does not exist.`

`sub_1400046A0` enables `SeDebugPrivilege`, then drives the by-name and tree
cases off `sub_1400045F0`, which is `NtQuerySystemInformation` with
`SystemProcessInformation` (class 5) into a buffer that grows until the query
fits. The reconstruction reads the same information class and walks the
`SYSTEM_PROCESS_INFORMATION` records through a struct whose named offsets land
exactly where the original indexes them (creation time at 0x20, image-name
UNICODE_STRING at 0x38, PID at 0x50, parent PID at 0x58). The tree walk climbs
each candidate's parent chain until it reaches the root, and it only considers a
candidate whose creation time is at or after the root's. That creation-time guard
is what keeps a recycled PID from being read as a descendant. The low bit of the
PID field doubles as a visited marker in the original, since real PIDs are
multiples of four. The reconstruction instead collects the kill set into a sorted
set, which gives the same single-kill-per-process result.

### Result messages

All result messages go to stdout. Local success:

- one process by name `Process %s killed.`
- one process by PID `Process %d killed.`
- many by name, no tree `%d processes named %s killed.`
- many by name with tree `%d processes named %s and their descendants killed.`
- many by PID with tree `%d processes descended from and including %d killed.`

Local failure prints `Unable to kill process %s:` or the `%d` form, then
`Process does not exist.` for code 87, otherwise the FormatMessage string on stderr.

### Remote kill

`sub_140004E00` deploys a bundled `PSKLLSVC.EXE` helper to the target's `ADMIN$`,
starts it through the SCM as service `PSKLLSVC`, then connects to its
`\\computer\pipe\pskllsvc` named pipe and exchanges a fixed 0x118-byte packet.
The packet is a leading `isName` byte, the name at offset 1, the PID at offset
0x108, the tree flag at offset 0x10C, and on the way back a status DWORD at
0x110 and a kill count at 0x114. On a nonzero status it prints
`Error killing process ... on %s:` and, for code 87, `Process %s does not exist
on %s.` Afterward it removes the service. The alternate credentials flow through
`WNetAddConnection2A` to `\\computer\IPC$`.

## Validation

Original and rebuild (x64 Release) run with the same arguments and `-nobanner`,
stdout and stderr compared, exit codes compared. Every live kill targeted a
throwaway process spawned for the run and addressed by the PID it reported, never
a shared name or a real process. The successful and tree cases used two fresh
dummies so each binary had its own live target, and the PID in the message was
normalized before the compare.

| Case | Target | stdout | stderr | exit |
|------|--------|--------|--------|------|
| banner plus usage, no args | n/a | identical | identical | -1 / -1 |
| bad argument `-x` | n/a | identical | identical | -1 / -1 |
| nonexistent PID `999999` | n/a | identical | identical | -1 / -1 |
| kill by PID | own hidden `ping` dummy | identical template | identical | 0 / 0 |
| kill by unique name | own renamed dummy | identical | identical | 0 / 0 |
| tree kill by PID | own `cmd` plus child `ping` | identical template | identical | 0 / 0 |

Sample outputs reproduced exactly:

```
Process 18888 killed.

Unable to kill process 999999:
Process does not exist.

3 processes descended from and including 160556 killed.
```

The tree case killed the same count as the original (the `cmd` root, its
`conhost`, and the child `ping`), which confirms the creation-time-guarded walk
matches. The remote path is reproduced but validated locally only.

### Refactor re-validation (unit split)

The single `PsKill.cpp` was split into `pskill`-namespace unit headers with
behaviour unchanged: `PsKillCommon.h` (the RAII `ProcessHandle`, `ClearLine`,
`EnablePrivilege`), `ProcessSnapshot.h` (the `NtQuerySystemInformation` record
layout, the snapshot, the name match, and the ancestry walk), `KillProcess.h`
(`KillProcessById`, `KillLocal`, `KillRemote`, and the remote packet),
`CommandLine.h` (`Options` and the parse), and `Usage.h`. `PsKill.cpp` keeps the
banner constants and `main`. Free functions and globals were made `inline`, the
`ProcessHandle` class was kept, the sub_ map stayed in the function table above
rather than in the source banner, and every file was run through the repo
`.clang-format`. After the split both x64 configurations build clean, and the
`-?` help page stays byte-identical to the original under `-nobanner` (422 bytes,
`cmp` clean). This was a code-motion plus formatting pass with no logic change, so
no live kill was re-exercised.

## Build

VS 2022 Community MSBuild, v143, Debug and Release for x64 and Win32, all four
clean at the repo policy (`/W4 /WX /permissive-`). The Win32 pair failed until the
2026-11-22 fix pass, because the local process-record layout held only the x64
offsets. `tests\build-matrix.ps1 -Only PsKill` builds all four.

```
MSBuild src\PsKill\PsKill.vcxproj /p:Configuration=Release /p:Platform=x64
MSBuild src\PsKill\PsKill.vcxproj /p:Configuration=Release /p:Platform=Win32
```

## Shared framework reuse

PsKill reuses `src/common/PsTools.h` (read-only) for `PrintBanner`, `StripFlag`,
`AcceptEula`, `PrintSystemError`, `LocalComputerName`, `PromptHiddenPassword`,
`RemoteConnect`, and `RemoteDisconnect`. Since 2026-11-22 it also takes the
`SYSTEM_PROCESS_INFORMATION` layout and the growing query from `NtDefs.h`, reads
the snapshot and the helper's reply through `ByteReader.h`, owns its handles
through `UniqueHandle.h`, wipes the password with `Wipe.h`, and enters through
`AnsiArgs.h`. It does not use the shared
`ParseCommandLine` or `ForEachComputer`, because PsKill accepts a single computer
and one PID-or-name target rather than the comma and response-file target lists
the rest of the suite take. The parse grammar, the `-t` switch, the PID-or-name
target, the process snapshot, the kill primitives, and the tree walk are all
implemented locally in `PsKill.cpp`.

## Deviations

1. **Remote helper service.** The original deploys a bundled `PSKLLSVC.EXE` to
   the remote `ADMIN$`, starts it through the SCM, talks to its named pipe, and
   removes it. That helper binary is out of scope, so the rebuild reproduces the
   faithful client half (the 0x118-byte request and response, the status and
   count fields, the credential connect, and the exact message and error paths)
   and leaves the service auto-deploy unreproduced. Validated locally only, as
   allowed.
2. **Single snapshot.** The original re-snapshots the process list in a loop to
   catch children spawned while a parent is being killed. The rebuild takes one
   snapshot and computes the full tree up front, which is correct for the ordinary
   case and skips the race rescan. The validated tree case gives the same count.
3. **Error-message flags.** Superseded on 2026-11-22. `pstools::PrintSystemError`
   now passes `FORMAT_MESSAGE_IGNORE_INSERTS` as `sub_1400035C0` does, so this is
   no longer a deviation.
4. **OS version gate.** The original's Windows XP or higher check is dropped as
   always true on supported systems.
5. **Banner source.** The banner fields and version are fixed constants rather
   than read from a version resource at run time. The output is identical.

## Note on scope

Built from `sysinternals.sln`.

## Helper pipe opened at identification level (2026-11-22)

The client for the helper pipe, which the recreation never installs, now opens it with `pstools::kHelperPipeFlags` (`SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION`). Before, whoever created the pipe first received an impersonation token for the caller, usually an elevated admin. The error path when no helper is present is unchanged. Checked with a squatter on `\\.\pipe\pskllsvc`: flags 0 hand it an Impersonation token, the new flags and the rebuilt `pskill \\. ...` hand it Identification only. A squatter can still forge the reply, which is review item S-M24.

## Review fix pass (2026-11-22)

Changes, each with its review row:

- **Win32 builds (T-H4, A-M8, C-M1).** `ProcessSnapshot.h` dropped its x64-only
  record struct and uses `rews::nt::SystemProcessInformation` and
  `rews::nt::QuerySystem` from `common\NtDefs.h`, whose layout is checked on both
  architectures. The query grows to the size the call reports instead of 10,000
  bytes a step, so a snapshot takes two calls here where the old loop took one
  per 10,000 bytes of process list (T-H6, counted by a hardware breakpoint in
  PsKillTests). The records are walked through `ByteReader`, and an image name is
  read only when its buffer lies inside the snapshot.
- **Reused PIDs (S-L35).** Every kill taken from the snapshot (by name, and the
  tree kill) checks the handle's creation time against the one the snapshot saw
  before it terminates. A PID the system gave to a new process since the
  snapshot is skipped and counts as code 87. A single kill by PID without `-t`
  takes no snapshot and is unchanged.
- **Helper replies (S-M24, T-M10).** The reply must be a whole 0x118-byte
  packet, read through `ByteReader`. A short reply now takes the "Error
  communicating ... The process may not have been killed:" path with
  `ERROR_INVALID_DATA`. Before, a two-byte reply left the request's zero status
  in place and the tool printed `Process 999999 on . killed.` and exited 0
  (shown against the old build with the squatter).
- **Pipe timeout (C-L9).** The pipe is opened overlapped, and the write and the
  read each wait at most 60 seconds, after which the I/O is cancelled and the
  same error path prints the wait-timeout message.
- **Alternate credentials (S-L15).** With `-u`, a failed `\\computer\IPC$`
  connect ends the run.
- **Console line clear (C-L8).** `ClearLine` writes one `fprintf` instead of one
  character per column, and keeps the caller's last error.
- **Handles and secrets (B-L3, S-M22).** `ProcessHandle` is gone in favour of
  `rews::UniqueHandle`, the pipe is a `rews::UniqueFile`, the token in
  `EnablePrivilege` is owned, and the `-p` copy in `Options` is wiped on exit.
- **Entry point (B-M5).** `main` became `AnsiMain` behind a `wmain` that calls
  `rews::RunAnsiMain`.
- **Banner comment (D-M9).** Now says the last two banner slots carry the
  recreation credit.

### Deliberate deviations (2026-11-22)

1. **Failed alternate-credential connect.** IDA on `sub_140003F20` shows the
   original stores the `WNetAddConnection2A` result in a flag and carries on,
   so a wrong password silently falls back to the caller's own account for the
   helper deploy. The rebuild prints `Couldn't access <computer>:` (the
   original's own text for an unreachable target, `sub_140003F20`) and the
   connect error on stderr, and exits -1. Acting on a remote host under a
   different account than the one the operator named misleads the operator and
   the target's audit log.
2. **Short or late helper replies.** A reply shorter than the packet, or none
   within 60 seconds, is a failure. The original waits forever and accepts any
   length.
3. **Last error kept across the line clear.** The original's `sub_140003100`
   calls `GetConsoleScreenBufferInfo`, which fails with `ERROR_INVALID_HANDLE`
   when stdout is not a console, and the caller then prints
   `The handle is invalid.` instead of the real error. The rebuild prints the
   real error, for example `The system cannot find the file specified.` when no
   helper pipe exists.
4. **Reused PID in a snapshot kill.** Reported as not existing instead of
   killed (S-L35 above).
5. **Unrepresentable arguments.** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1, instead of being
   best-fit mapped (B-M5).

### Validation (2026-11-22)

- `tests\build-matrix.ps1 -Only PsKill`: 4 of 4 configurations clean,
  `check-hardening` 4 binaries clean. The two Win32 entries in the matrix's
  known-failure list now pass (request filed for the lead to remove them).
- `tests\run-tests.ps1 -Only PsKillTests`: the unit tests in Debug and Release
  for Win32 and x64 and in Asan x64 (synthetic and hostile snapshots on
  `GuardedBuffer`, every truncation, random mutations of a live snapshot, the
  live snapshot finding the test itself, the call count, the tree walk with a
  reused PID, the creation-time check on a child of the test, a tree kill of a
  child and grandchild of the test, the reply parser at 0, 2, 4, 0x110, 0x117,
  0x118 and 0x119 bytes, and the pipe exchange against an in-process helper
  that answers fully, answers two bytes, closes, or never answers). Analyze x64
  builds clean.
- `integration.ps1`: the squatter on `pskllsvc` with no reply, two bytes, a
  whole packet with status 87 and one with status 0. Identification level in all
  four, client exit -1, -1, -1 and 0. Then the rebuild and the original each
  kill a child of the test by PID and a child with its grandchild by `-t`.
  Output, exit code and survivors are the same for both.
- `tests\regress.ps1 -Tool PsKill` against `pskill64.exe`: 8 cases (usage, help,
  bad switch, two targets, `-p` without `-u`, missing PID, missing name, tree
  of a missing PID) for Release x64 and Release Win32, 16 of 16 identical.
- Before and after on the rebuild through quietrun (the same eight plus
  `\\. 999999`): identical except stderr of `\\. 999999`, which now names the
  real error (deviation 3).

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds.
