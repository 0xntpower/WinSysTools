# PsInfo (Sysinternals PsInfo64.exe v1.79)

Source-accurate C++20 console reconstruction. Prints system information for a
local or remote computer: uptime, kernel version, product type and version,
service pack, build, registered owner and organization, IE version, system root,
processors, processor speed and type, physical memory, and video driver, with
optional installed hotfixes (`-h`), installed software (`-s`), and disk volume
information (`-d`). Reuses the shared PsTools command-line front end.

- Original: `targets/sysinternals/PsInfo64.exe` (x64, MSVC, static CRT, console, Unicode)
- Rebuild: `src/PsInfo/PsInfo.cpp` (banner and entry point) with the per-concern
  headers `PsInfoUtil.h` (base), `CommandLine.h` (tool-flag parse), `SubReports.h`
  (hotfix, software, disk), `SystemInfo.h` (gathering), and `InfoPrint.h` (output),
  all in a `psinfo` namespace, plus `src/common/PsTools.h` (read-only). Project
  `src/PsInfo/PsInfo.vcxproj` (console, v143, stdcpp20, Unicode, static CRT)
- Engine: IDA idalib MCP primary. The logic decompiled cleanly, no rea cross-check needed.

## What it does

```
Usage: psinfo [-h] [-s] [-d] [-c [-t delimiter]] [filter] [\\computer[,computer[,..]]|@file [-u Username [-p Password]]]
```

With no argument it prints the system information block for the local machine. A
positional filter limits the block to fields whose name starts with the filter.
`-h`, `-s`, and `-d` append the hotfix, software, and disk sections. `-c` prints
one comma-separated row with no labels, and `-t` overrides the delimiter. The
target can be the local system, remote computers, a domain wildcard, or a
response file. `-u` and `-p` supply alternate credentials. `-accepteula` and
`-nobanner` are the standard Sysinternals switches.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `main` 0x140007D10 | OS gate, banner, EULA, parse, optional password prompt, run per computer |
| `sub_140005E20` | Argument parser (`-h -s -d -c -t`, filter, `\\computer`, `@file`, `-u`, `-p`) |
| `sub_1400079C0` | Usage |
| `sub_140004D20` | Per-computer driver: connect, collect, print |
| `sub_1400035C0` | Remote connect: optional LogonUser plus impersonate, then RegConnectRegistry |
| `sub_140004E70` | Collect every field from the registry, memory, hotfix, software, uptime |
| `sub_140006670` | Printer: field layout, product-type logic, disk, hotfix, software |
| `sub_140007730` | Recurse `Software\Microsoft\Updates`, one hotfix per key with a Description |
| `sub_140007520` | Split Internet Settings MinorVersion into `Internet Explorer - <token>` entries |
| `sub_1400048F0` | Local disks: GetLogicalDrives plus volume name, type, free bytes |
| `sub_140006440` | Legacy CPU-name lookup from processor_identifier family or model, fallback only |
| `sub_140006210` | WMI product-activation probe, result stored but never printed in v1.79 |
| `sub_1400017D0` | The wide printf used for every stdout line |

### Fields and their sources

The block is a fixed set of fields, each a 27-character label followed by the
value. All values are read with the wide registry APIs:

- Uptime, from the PDH `\System\System Up Time` performance counter, split into
  days, hours, minutes, seconds, each unit pluralized with an `s` when not 1.
- Kernel version, `ProductName` and `CurrentType` joined with a comma, under
  `Software\Microsoft\Windows NT\CurrentVersion`.
- Product type, derived from `ProductOptions\ProductType` (WinNT, ServerNT,
  LanmanNT), the `ProductSuite` multi-string, and the major and minor parsed from
  `CurrentVersion`. A client WinNT system with major >= 5 reads Professional.
- Product version, the `CurrentVersion` string.
- Service pack, the `CSDVersion` string with a leading `Service Pack ` stripped
  (default `0`), plus `SubVersionNumber`.
- Kernel build number, `CurrentBuildNumber`.
- Registered organization and owner, `RegisteredOrganization` and
  `RegisteredOwner`.
- IE version, `Internet Explorer\Version Vector\IE`, or `Unknown` when empty.
- System root, `SystemRoot`.
- Processors, `Session Manager\Environment\number_of_processors`.
- Processor speed, `CentralProcessor\0\~MHz` rounded up to the nearest 5, printed
  as MHz below 1000 and as `d.d GHz` at or above.
- Processor type, `CentralProcessor\0\ProcessorNameString` with leading spaces
  dropped, or the raw `processor_identifier` when that string is absent.
- Physical memory, `GlobalMemoryStatusEx` total physical rounded up to an even MB.
- Video driver, `DriverDesc` under the first display-class subkey `00NN`.

### Hotfix, software, disk

`-h` collects three sources into one list, in order: a recursive walk of
`Software\Microsoft\Updates` keyed by the `Description` value, the subkeys of
`Windows NT\CurrentVersion\Hotfix` keyed by subkey name with a substring dedup
against entries already seen, and the Internet Settings `MinorVersion` split on
the semicolon into `Internet Explorer - <token>` entries. Each row shows the key
last-write date formatted with `GetDateFormatW`, or `n/a` when there is no time.

`-s` enumerates `Windows\CurrentVersion\Uninstall`, reading `DisplayName` and
`DisplayVersion`, and keeps the list sorted ascending by name with an ordinal
compare, inserting before the first element that is not less than the new one.

`-d` walks the logical drives and reads the volume label, file-system name, drive
type, total size, and total free bytes. The size columns switch between GB, MB,
and KB by magnitude. The free percentage is free over total.

### The CSV and filter modes

`-c` sets one flag that suppresses every label, replaces the line header with the
bare computer name, and swaps the per-field terminator from a newline to the
delimiter. The same field format strings serve both modes, so the kernel-version
value with its internal comma splits into two CSV fields exactly as the original
does. The positional filter prints a field only when its name starts with the
filter text compared case-insensitively over the filter length.

### The shared PsTools front end

Banner, EULA gate, target-list parsing, target iteration, local identity, and
error text are reused from `src/common/PsTools.h` unchanged. PsInfo strips its own
`-h -s -d -c -t` flags first, then hands the rest to the shared parser, whose
account slot carries the field filter. The EULA flag is written to
`HKCU\Software\Sysinternals\PsInfo\EulaAccepted` as DWORD 1, which was confirmed
against the original.

## Validation

Original and rebuild (x64 Release) run with the same arguments and `-nobanner`,
stdout compared. The volatile fields (uptime, free memory, free disk) are
normalized before the compare, everything else matches byte for byte. No license
key or product id is shown by this tool, and the registered owner value was not
recorded here.

| Arguments | stdout result |
|-----------|---------------|
| (default) | identical except the uptime value |
| `-h` | identical after normalizing uptime |
| `-s` | identical after normalizing uptime (363 applications, same order and format) |
| `-d` | identical after normalizing uptime and the free columns (totals, type, format, label all match) |
| `-c` | identical after normalizing the uptime field |
| `-c -t "\t"` | tab-delimited row, matches |
| `service` filter | identical (single Service pack field) |
| `proc` filter | identical (Processors, Processor speed, Processor type) |

The stable sample block reproduced exactly (owner value masked here):

```
System information for \\<COMPUTER>:
Uptime:                    5 days 18 hours 51 minutes 18 seconds
Kernel version:            Windows 10 Pro for Workstations, Multiprocessor Free
Product type:              Professional
Product version:           6.3
Service pack:              0
Kernel build number:       26300
Registered organization:   
Registered owner:          <masked, matches original>
IE version:                9.0000
System root:               C:\WINDOWS
Processors:                16
Processor speed:           3.6 GHz
Processor type:            AMD Ryzen 7 3700X 8-Core Processor             
Physical memory:           65448 MB
Video driver:              
```

Disk header and totals matched, for example
`Volume Type       Format     Label                      Size       Free   Free`
and `    C: Fixed      NTFS                            1675.82 GB` with only the
free columns varying. The single hotfix entry
`n/a           Internet Explorer - 0` comes from the Internet Settings
MinorVersion source and matched exactly.

### Re-validation after the unit refactor

The single `PsInfo.cpp` was split into the `PsInfoUtil.h`, `CommandLine.h`,
`SubReports.h`, `SystemInfo.h`, and `InfoPrint.h` units, behaviour unchanged, then
rebuilt x64 Debug and Release clean. Original and rebuild were rerun with
`-nobanner -accepteula` and stdout compared again:

- default, `-h`, `-s`: identical once the uptime line is normalized (`-s` still 363
  applications, same order and format).
- `-d`: identical once the uptime line and the volatile free columns are normalized,
  with the totals, type, format, and label all matching.
- `-?`: the usage body from the `returns information` line through the `-nobanner`
  line is byte-for-byte identical. Only the banner block differs, which is deviation
  4 (the rebuild carries its own banner rather than the original copyright line).

## Build

VS 2022 Community MSBuild, v143, Debug and Release for x64 and Win32, all four
clean at the repo policy (`/W4 /WX /permissive-`). The Win32 build reads
Kernel version and the other CurrentVersion fields from the 32-bit registry
view, as the original's own 32-bit build does, so on a 64-bit system those
fields can differ from the x64 build and from `PsInfo64.exe`. The hotfix
sources come from the 64-bit view in both builds (see the 2026-11-22 cleanup
pass below).

```
MSBuild src\PsInfo\PsInfo.vcxproj /p:Configuration=Debug   /p:Platform=x64
MSBuild src\PsInfo\PsInfo.vcxproj /p:Configuration=Release /p:Platform=x64
```

## Deviations

1. **Remote disk and uptime over PSINFSVC**. The original deploys a bundled
   PSINFSVC helper to the remote `ADMIN$`, starts it through the SCM, and reads a
   data block from its `\pipe\psinfsvc` named pipe for the parts that cannot come
   from the remote registry. That helper binary is out of scope, so the rebuild
   reproduces the local path fully and the remote registry connect (RegConnect
   plus impersonation) for the registry-based fields, and leaves the service
   auto-deploy unreproduced, matching how PsGetSid handles its own helper service.
   Validation was local only, as allowed.
2. **Legacy CPU-name table**. `sub_140006440` maps a processor_identifier family
   and model to a hardcoded CPU name, a path reached only when
   `ProcessorNameString` is absent (pre-2001 CPUs). The rebuild falls back to the
   raw `processor_identifier` instead. Not exercised on supported hardware.
3. **Product activation probe**. `sub_140006210` queries
   `Win32_WindowsProductActivation` over WMI and stores the result, but v1.79
   never prints it, so no activation, expiration, or product-id line exists in
   this version and the probe is omitted.
4. **Usage banner**. The original reprints the banner from inside its usage
   routine even under `-nobanner`. The rebuild prints the banner from main, which
   matches the normal path exactly, so a usage error combined with `-nobanner`
   omits the banner. The program name in the usage line is the fixed `psinfo`,
   matching the original.
5. **OS version gate**. The original "Windows XP or higher" check is dropped as
   always true on supported systems.
6. **Banner source**. The banner fields and version are fixed constants rather
   than read from a version resource at run time. The output is identical.
7. **Fixed buffers**. The original reads most registry values into 260-character
   buffers. The rebuild reads them in full, a fidelity improvement that differs
   only for a value longer than that, which none of these fields reach here.
8. **EULA interactive fallback**. The rebuild uses the shared console Y/N prompt.
   The GUI dialog the original shows on an interactive desktop is not reproduced,
   which a console tool does not need.

## Note on scope

Built from `sysinternals.sln`.

## Elevation

The rebuild and the original both run asInvoker. Every validation run in this
note, the 2026-11-22 ones included, ran at medium integrity, not elevated. The
local report reads HKLM keys that standard users can read. A remote query needs
an account with remote registry access on the target, given by the caller's own
token or by `-u` and `-p`.

## Exit codes

0 when every computer was queried. -1 for a usage error, for `Eula declined.`
(printed on stdout), and for one computer that could not be
queried. A list (`@file`, `\\*`, a comma list) returns 1 when a computer failed,
when the `@file` cannot be opened or names no computer, or when domain
enumeration fails, which are the original's codes (F0b, IDA on `sub_140003000`
and `main`). Where some computers succeed and some fail, the original returns 0
because one succeeded, and the rebuild returns 1 on purpose (1B-L4, the shared
fold in `PsTools.h`, a deliberate deviation). An `@file` line is read whole
whatever its length, where the original's `fgetws` overruns its stack buffer on
a long line (F0b-4).

## Review fix pass (2026-11-22)

Changes, each with its review row:

- **Subkey walk (S-L20, B-L4).** The three `RegEnumKeyW(key, i, name, 0x208)`
  calls claimed 520 characters for a 264-character buffer. They are now
  `RegEnumKeyExW` through `EnumSubKey`, which passes the buffer's own size, and
  the Uninstall subkeys open with `RegOpenKeyExW` and `KEY_READ` instead of
  `RegOpenKeyW`.
- **One read per value (C-L3).** `ReadString` reads into a 512-character stack
  buffer first and only reads again, at the reported size, for a longer value.
  The one difference from the old probe-then-fetch is corrupt data: an odd-length
  `REG_SZ` now loses its dangling byte instead of turning it into one more
  character (PsInfoTests pins both).
- **Alternate credentials (S-L44).** A failed `LogonUserW` or
  `ImpersonateLoggedOnUser` ends that computer with `Could not connect to
  <computer>:` and the error, where it used to carry on as the caller. The token
  is a `rews::UniqueHandle`, and `RevertToSelf` runs only after a successful
  impersonation. The error of a failed collect is kept across the cleanup.
- **Options passed, not global (1B-L5).** `ConnectRoot` and `Collect` take
  `const Options&`. `InfoPrint.h` and `CommandLine.h` still use `g_opt`, they
  were not otherwise touched.
- **List exit codes (S-L45 follow-up).** A failed list form exits 1 again, as the
  original, where the first F0b mapping gave -1.
- **Secrets (S-M22).** The widened `-p` password in `g_opt` is wiped on exit.
- **Entry point (B-M5).** `main` became `AnsiMain` behind a `wmain` that calls
  `rews::RunAnsiMain`.
- **Banner comment (D-M9).** Now says the last two banner slots carry the
  recreation credit.
- **Sign of the speed fields.** The MHz and GHz prints pass `int` to `%d`, as
  /analyze asked. The printed values are the same.

Deliberate deviations added in this pass: the S-L44 failure path, the odd-length
`REG_SZ` read, the partial list fold (Exit codes), and unrepresentable arguments
refused with exit 1 (B-M5, the original is a Unicode program).

Observed and left as it was, not routed to this pass: the original ends its
`Querying information for <computer>...` progress line on stderr with one more
CR than the rebuild. Fixed in the cleanup pass below.

### Validation (2026-11-22)

- `tests\build-matrix.ps1 -Only PsInfo`: 4 of 4 clean, `check-hardening` 4
  binaries clean.
- `tests\run-tests.ps1 -Only PsInfoTests`: Debug and Release for Win32 and x64
  and Asan x64 pass, Analyze x64 builds clean. `ReadString` against the old
  reader on invented values of 0 to 5000 characters around the stack size,
  unterminated, odd-length, embedded NUL, empty and missing, in a throwaway HKCU
  key, `EnumSubKey` with a 255-character subkey and with a buffer too small, and
  the processor-name trim, size strings and tool-flag strip.
- `tests\regress.ps1 -Tool PsInfo` against `PsInfo64.exe`: 4 filter cases with
  no clock-dependent field, Release x64, 4 of 4 identical on stdout and exit
  (stderr ignored for the CRLF above).
- By hand against `PsInfo64.exe` through quietrun, with the uptime normalized:
  the default report under filters, `-h -s`, `-c -t`, `-s -c`, `-h -c`, and the
  missing and empty `@file` cases identical on stdout and exit. Only the usage
  banner (deviation 4) and the progress CRLF differ.
- Before and after on the rebuild (9 cases, x64 and Win32, uptime normalized):
  identical except the two `@file` exit codes, -1 before and 1 now, the
  original's value.

## Cleanup pass (2026-11-22, F3b)

IDA on `PsInfo64.exe` (`sub_140004D20`, `sub_140004E70`, `sub_1400035C0`,
`sub_140002F80`, `sub_140007730`, `sub_140007520`), checked against the real
32-bit `PsInfo.exe` from Sysinternals Live (v1.80, Microsoft signature valid,
run through quietrun only to settle the registry view).

- **Progress line.** The original prints `Querying information for <computer>...`
  with no CR and wipes it once the data is in with `sub_140002F80`: a CR, one
  space short of the console width of stdout, and a CR. With stdout redirected
  the width is 0, so the bytes are `...\r\r`. The rebuild baked one CR into the
  progress text. It now prints the text bare and wipes it the same way through
  `ClearProgressLine`, which caches the width once a query succeeds as the
  original does. Under `-c` nothing is printed and nothing is wiped, except
  that a failure wipes before its error.
- **Remote progress and errors.** For a remote computer the original first
  prints `\rConnecting to <computer>...` (not under `-c`) and wipes it once
  connected. A failed `RegConnectRegistryW` prints `Cannot connect to remote
  registry on <computer>:` and the error, then the wipe, then `Could not
  connect to <computer>:` and the error again. A failed `LogonUserW` or
  `ImpersonateLoggedOnUser` does the same with `Cannot log on to <computer>:`.
  The rebuild had none of the first three. All of it now matches, byte for
  byte on a `.invalid` name with and without `-c` and with `-u`, x64 and Win32.
  Each progress print flushes stdout, as the original does.
- **S-L44 correction.** `sub_1400035C0` returns the logon error and
  `sub_140004D20` ends that computer with it, so a failed logon stopping the
  computer is the original's behaviour, not a deviation. The earlier entry
  listing it as one is withdrawn.
- **Hotfix sources in the 64-bit view.** `sub_140004E70` asks
  `IsWow64Process` and, under WOW64, ORs `KEY_WOW64_64KEY` into the access for
  `Software\Microsoft\Updates` (recursively), the `Hotfix` key and its subkeys,
  and `Internet Settings`. Every other key opens with plain `KEY_READ`. The
  rebuild now does the same through `HotfixAccess()`. On this machine both
  views hold no hotfix data, so the `-h` output does not change here.
- **Kernel version on Win32.** Left as it was. The 32-bit original prints
  `Windows 10 Enterprise` on this machine, the same as the Win32 rebuild and
  unlike `PsInfo64.exe` (`Pro for Workstations`), because CurrentVersion is
  read without `KEY_WOW64_64KEY` and the WOW64 copy of `ProductName` differs.
  The Win32 rebuild matches the 32-bit original on `kernel`, `-h` and `-s -d`
  apart from the one line below.
- **Deliberate deviation (2026-11-22): physical memory on Win32.** The 32-bit
  original v1.80 prints `Physical memory: 4008 MB` on a 64 GB machine, a 32-bit
  cap. The Win32 rebuild keeps the full value from `GlobalMemoryStatusEx`, as
  the x64 original does. The guide allows full data where the original
  truncates.
- **Error code kept across the cleanup.** `Unable to query system information`
  now prints the error saved after the collect, so the wipe and the message
  print cannot replace it.

Observed, not changed: under `-c` the original prints no banner (`main` gates
`sub_1400029D0` on the CSV flag), where the rebuild still prints it on stderr.
Moving the banner after the parse also moves it after the EULA and password
prompts, which belongs with deviation 4, so it is left for a decision.

Validation:

- Baseline from the HEAD build, then after, against `PsInfo64.exe` through
  quietrun, raw bytes of stdout and stderr: `kernel`, `-c kernel`, `-h`,
  `-s -d` (uptime normalized) identical on both streams for x64.
  Before, stderr differed by the one CR on every non-CSV case.
- `tests\build-matrix.ps1 -Only PsInfo`: 4 of 4 clean, hardening 4 binaries
  clean.
- `tests\run-tests.ps1 -Only PsInfoTests`: 6 of 6. New `TestHotfixSources`
  checks the access mask for each bitness and walks an invented Updates,
  Hotfix and Internet Settings tree with it.
- `tests\regress.ps1 -Tool PsInfo`: 8 of 8, stderr now compared. Two new
  cases on `\\rews-nosuchhost.invalid`, with and without `-c`, x64 and Win32.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the copyright and company lines. Banner rows in the validation table above predate that change. Every row run with `-nobanner` still holds.
