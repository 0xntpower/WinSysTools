# PsShutdown

Source-accurate C++20 console reconstruction of Sysinternals **psshutdown64.exe v2.6**.

## SAFETY WARNING: read before touching this tool

PsShutdown really shuts the machine down. During the first attempt to recreate it, a validation run of the shutdown tool powered this machine off and killed the working session. **Never run the original `targets/sysinternals/psshutdown64.exe` with any argument, and never run the rebuild `src/PsShutdown` with anything other than `/?`.**

- The **original** bundles a working helper service and actually shuts down on almost any action invocation.
- The **rebuild**'s local path reaches `ImmediateShutdown` (a direct `ExitWindowsEx` or `SetSuspendState`) when the target is local, an action is set, and the countdown is 0. That call is not abortable by `shutdown /a`. The shared watchdog only catches a scheduled shutdown with a countdown, not an immediate one.
- Safe rebuild invocations, by code trace: `/?` (Parse returns false before `Worker`), `-a` (the abort bit skips the immediate branch and reaches the no-service connect error), and an action with a positive `-t` (a nonzero countdown skips the immediate branch and reaches the no-service connect error). Everything else is unsafe. Prefer `/?` only.
- Exception added 2026-11-22: the cases in `tests\PsShutdownTests\regress.cases.psd1` run both binaries, but each is an argument list the parser rejects (IDA on `sub_140005500`: every one returns through the usage printer, and `main` at `sub_140005EF0` then calls `exit(-1)` before the target loop). Add a case there only with the same proof.

## RE findings (IDA idalib, psshutdown64.exe v2.6)

- `main` `sub_140005EF0` runs the OS gate, the shared front end, the parser, and the per-target loop.
- Front end `sub_1400036C0` reads the version resource for the banner and runs the EULA gate (`HKCU\Software\Sysinternals\PsShutdown\EulaAccepted`).
- Usage `sub_140005B30` prints the switch help, then appends the live reason table from User32 `BuildReasonArray`.
- Parser `sub_140005500` has its own grammar (nine mutually exclusive action bits, force and allow-abort modifiers, `-t`, `-e`, `-m`, `-u`, `-p`, `-n`, `-v`, targets). No action named defaults to poweroff. More than one action prints usage.
- Per-target worker `sub_140004A90`: a local target with no countdown and no abort runs the immediate action directly through `sub_140004840` (`ExitWindowsEx`, Powrprof `SetSuspendState`) or `sub_140004820` (monitor off). Anything else goes through the service client.
- Service client `sub_140004D20` exchanges a 0x220-byte request over `\pipe\psshutdownsvc`. The 544-byte packet layout (flags, allow-abort, message, countdown, requesting user, reason, notify seconds, status) is recovered and reproduced.
- The service deploy and teardown (`sub_140003920` / `sub_140003F70`) and the bundled PSSDNSVC.EXE helper that runs the countdown, the notification dialog, and `InitiateSystemShutdownEx` are out of scope, the same way PsSuspend leaves PSSPNDSVC. The recreation reproduces the faithful client half and every message and error path.
- Shared helpers factored alongside: target iteration `sub_140003260` (single, comma list, @file, * domain), enable a privilege `sub_140003180` (OpenProcessToken, AdjustTokenPrivileges), clear console line `sub_140003100` (padding written to stderr), print a system error `sub_1400037F0` (FormatMessage, netmsg.dll for net codes).

## Build

VS 2022 Community MSBuild, v143, stdcpp20, Unicode, static CRT, SubSystem Console. Debug and Release for x64 and Win32 all build clean at the repo policy (`/W4 /WX /permissive-`, no CRT deprecation opt-out since 2026-11-22). Before the 2026-11-22 pass, Debug Win32 stopped in a Run-Time Check Failure 2 on every usage print and Release Win32 overwrote its stack silently (F0a-1, see below). Reuses `src/common/PsTools.h` read-only for the banner, EULA, local identity, hidden password prompt, error text, and target iteration. The parser and the action and service paths are local to `PsShutdown.cpp`.

## Validation (usage and error paths only, by design, zero shutdown risk)

This validation covers the usage text and the parser's error paths only. No action, no service exchange and no remote path was executed. The action and service paths are validated by code inspection against the decompiled `sub_*` map above, not by execution, because running either binary with an action can power the machine off. Usage was validated without executing the original at all (the 2026-11-22 pass below adds parse-failure runs of both binaries):

- The original's strings were extracted statically with our own Strings recreation run against `psshutdown64.exe` (Strings reads the file and does not execute it).
- The rebuild's `/?` output (the only psshutdown invocation run, Parse returns false before `Worker`) matches the original's usage description lines byte-for-byte (every checked line present in the original's strings).
- Machine uptime was unchanged across the whole validation, confirming no shutdown happened.

## Refactor into units plus HRC style pass (2026-11-18)

`PsShutdown.cpp` was split from one large file into a thin entry file plus five headers, each under `namespace psshutdown` with free functions and globals `inline` and classes kept:

- `ShutdownCommon.h` the action and modifier bit constants, the reason masks, `ClearLine`, `EnablePrivilege`, `Upper`.
- `CommandLine.h` the `Options` struct and the switch grammar (`ParseReason`, `ParseClockCountdown`, `Parse`).
- `Usage.h` the usage block and the live reason table (`PrintUsage`).
- `ServiceClient.h` the `ShutdownPacket`, the verb helpers, `FillRequestingUser`, and `ServiceClient`.
- `ShutdownActions.h` the immediate local actions (`ImmediateShutdown`, `MonitorOff`, `LocalLock`) and the per-target `Worker`.

The banner constants and `main` stay in `PsShutdown.cpp`. The move was byte-for-byte with no logic change. An order-independent comparison of the pre-refactor file against the combined new sources matched all 475 statement units, the only difference being a clang-format split of one banner string literal into two adjacent literals that the compiler rejoins. The immediate-shutdown guard is unchanged. Headers were wired into the project's ClInclude and `clang-format` was run over the whole tool.

Revalidated compile-only plus `/?` (zero shutdown risk, same discipline as the original validation):

- Debug and Release x64 both build clean (only the shared `/Ob2` to `/Ob3` note from `Directory.Build.targets`).
- A single `/?` run of the rebuilt Release binary was the only invocation executed. It printed the banner, the full usage block, and the live reason table, matching the documented usage above, and returned -1 (exit 255) before reaching `Worker`. No shutdown happened.
- The original `psshutdown64.exe` was not executed at any point, with any argument.

## Deviations

- The helper service binary and its countdown, notification dialog, and `InitiateSystemShutdownEx` call are reproduced by inspection only, the same boundary PsSuspend and PsExec take for their helper services.
- Live action execution (shutdown, reboot, logoff, lock, hibernate, suspend, monitor off, remote) was deliberately not performed on either binary for machine safety.
- The OS version gate is dropped, matching the PsSuspend precedent, because it is always true on supported systems.

## Runtime DLL search restricted (2026-11-22)

The entry point now calls `HardenDllSearch()` from `common/DllSearch.h` first, which sets `SetDefaultDllDirectories(LOAD_LIBRARY_SEARCH_SYSTEM32 | LOAD_LIBRARY_SEARCH_USER_DIRS)`. A runtime `LoadLibrary` by bare name (`Powrprof.dll`) no longer searches the exe folder, the current directory or PATH, so a DLL planted beside the elevated tool is not loaded. `/DEPENDENTLOADFLAG` only ever covered the static imports. No visible change on a normal system. The policy was checked with a standalone probe, not with this tool: a bare-name `VssApi.dll` load picks a planted copy beside the exe without the policy and the System32 copy with it. A planted `Powrprof.dll` case against PsShutdown itself needs the WinLab VM, see the 2026-11-22 pass.

## Helper pipe opened at identification level (2026-11-22)

The client for the helper pipe, which the recreation never installs, now opens it with `pstools::kHelperPipeFlags` (`SECURITY_SQOS_PRESENT | SECURITY_IDENTIFICATION`). Before, whoever created the pipe first received an impersonation token for the caller, usually an elevated admin. The error path when no helper is present is unchanged. The constant was checked with the squatter on `\\.\pipe\pskllsvc` against PsKill, which shares it, not against this tool: flags 0 hand it an Impersonation token, the new flags and the rebuilt `pskill \\. ...` hand it Identification only. A squatter case for PsShutdown itself belongs in the WinLab VM. A squatter can still forge a whole reply, and a short one is review item S-M24, fixed below.

## Review fix pass (2026-11-22)

Changes, each with its review row:

- **x86 reason table (F0a-1).** `ReasonList` gained the `capacity` field that
  `user32!BuildReasonArray` writes after the count. On x86 the old 8-byte struct
  took a 12-byte write, so Debug Win32 died in Run-Time Check Failure 2 on every
  usage print (exit 3 with the CRT "Debug Error!" box, caught by quietrun) and
  Release Win32 overwrote 4 stack bytes. PsShutdownTests fills a 256-byte buffer
  with 0xCC, calls `BuildReasonArray` and finds the last byte written: 12 on
  Win32 and 16 on x64, the size of the struct on each. Debug Win32 now prints the
  same usage as Release.
- **Helper replies (S-M24, T-M10).** The answer is read into its own packet and
  must be exactly 0x220 bytes, read through `ByteReader`. A short reply takes the
  "Error communicating ... The system may not have been shutdown:" path with
  `ERROR_INVALID_DATA`. Unit cases at 0, 2, 4, 0x110, 0x21C and 0x21F bytes and
  against an in-process helper that answers two bytes.
- **Pipe timeout (C-L9).** The pipe is opened overlapped, and the write and the
  read each wait at most 60 seconds, after which the I/O is cancelled and the
  same error path prints the wait-timeout message.
- **Alternate credentials (S-L15).** `-u` and `-p` now reach
  `\\computer\IPC$` before the pipe for every action but abort, as the original's
  deploy does (`sub_140004D20` passes them to `sub_140003920`, whose
  `sub_140004150` calls `WNetAddConnection2A`). The recreation used to prompt for
  the password and then never use it. A failed connect ends that target.
- **CRT deprecation sites (B-M2).** Two `strncpy`, four `sscanf` and two
  `_strupr` became `strncpy_s` with `_TRUNCATE` on a zeroed packet, `sscanf_s`
  and `_strupr_s`. The `-n` and `-v` checks stay `== 0` as `sub_140005500` has
  them, so an empty value is still accepted. The `RewsCrtDeprecated` opt-out is
  gone from the project.
- **Console line clear (C-L8).** `ClearLine` is one `fprintf` and keeps the
  caller's last error.
- **Checked loads.** `ImmediateShutdown` returns false when `Powrprof.dll` does
  not load, and the usage path skips the reason table when `User32.dll` is not
  mapped, instead of passing a null module to `GetProcAddress`.
- **Handles and secrets.** The token handles and the pipe are owned by
  `rews::UniqueHandle` and `rews::UniqueFile`, and the `-p` copy in `Options` is
  wiped on exit.
- **Entry point (B-M5).** `main` became `AnsiMain` behind a `wmain` that calls
  `HardenDllSearch()` first and then `rews::RunAnsiMain`.
- **Banner comment (D-M9).** Now says the last two banner slots carry the
  recreation credit.

### Exit codes

`Eula declined.` returns 1. A usage error returns -1. Otherwise the run returns 0
when every target succeeded and 1 when any failed, from the shared
`pstools::ForEachComputer`. A single target returns its worker result directly
(0 or 1). An `@file` that cannot be opened, a failed domain enumeration and a list
with no target return 1, as the original does (F0b, IDA on the shared target loop
in PsGetsid64, PsInfo64 and pspasswd64). An `@file` line longer than 259
characters is read as one target. Where some targets fail and some succeed, the
original exits 0 because one succeeded. The recreation exits 1 on purpose, so a
partial failure never looks like success to a script (1B-L4, lead decision, a
deliberate deviation in `src\common\PsTools.h`).

### Deliberate deviations (2026-11-22)

1. **Failed alternate-credential connect.** The original stores the
   `WNetAddConnection2A` result in a flag and carries on as the caller. The
   rebuild prints `Couldn't access <computer>:` and the connect error on stderr
   and fails that target.
2. **Short or late helper replies.** A reply shorter than the packet, or none
   within 60 seconds, is a failure. The original waits forever and accepts any
   length.
3. **Last error kept across the line clear.** In a redirected run the original's
   cached console query fails on every call and overwrites the error that the
   next line prints, so every connect error reads `The handle is invalid.`. The
   rebuild prints the real error.
4. **Multi-target exit fold.** See Exit codes above.
5. **Unrepresentable arguments.** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1 (B-M5).

### Validation (2026-11-22)

Still usage and error paths only on this machine. Every case below is one the
parser rejects. IDA on `sub_140005500` confirms each returns through the usage
printer `sub_140005B30` before any target is touched, and PsShutdownTests checks
the same arguments fail `psshutdown::Parse`. Uptime was unaffected.

- `tests\build-matrix.ps1 -Only PsShutdown`: 4 of 4 clean with no opt-out,
  `check-hardening` 4 binaries clean.
- `tests\run-tests.ps1 -Only PsShutdownTests`: Debug and Release for Win32 and
  x64 and Asan x64 pass, Analyze x64 builds clean. The test compiles
  `ServiceClient.h` and `Usage.h` but not `ShutdownActions.h`, so the immediate
  actions are not in the test binary. It covers the `BuildReasonArray` write
  size, 14 rejected and 7 accepted argument lists, the `-e` folding against the
  `SHTDN_REASON_*` constants, the reply parser, the pipe exchange against an
  in-process helper (full, two bytes, closed, never answering) and the last error
  across `ClearLine`.
- `tests\regress.ps1 -Tool PsShutdown` against `psshutdown64.exe`: 10
  parse-failure cases (no arguments, `-?`, a bad switch, two actions, lock with a
  countdown, a bad reason, a reason with lock, `-t` with no value, two computers,
  a stray word) for Release x64 and Win32, 20 of 20 identical, usage and reason
  table included.
- Before and after on the rebuild, the same 10 cases in Release x64, Release
  Win32 and Debug Win32: Release byte-identical, Debug Win32 went from exit 3 and
  a CRT box to the Release output.
- Not run: the squatter on `psshutdownsvc` (T-H3, T-M10) and the planted
  `Powrprof.dll` case. Both belong in the WinLab VM, and the VM refused a
  checkpoint on 2026-11-22 (`Checkpoint-VM`: the `.avhdx` "is corrupted and
  unreadable", 0x80070570), so they were not run. The client exchange they would
  exercise is covered by the unit tests above.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds.
