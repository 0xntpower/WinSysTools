# PsPing (Sysinternals psping64.exe v2.12)

Source-accurate C++20 console reconstruction. Reproduces the two ping engines the
tool is built around, ICMP ping and TCP connect ping, with their per-ping lines,
the summary statistics, and the latency histogram. Uses the shared PsTools front
end for the banner and the EULA gate.

- Original: `targets/sysinternals/psping64.exe` (x64, MSVC, static CRT, console)
- Rebuild: `src/PsPing/PsPing.cpp` (banner and entry) plus the unit headers
  `PingCommon.h`, `Usage.h`, `Statistics.h`, `CommandLine.h`, `IcmpPing.h`, and
  `TcpPing.h`, all under a `psping` namespace, with `src/common/PsTools.h`, project
  `src/PsPing/PsPing.vcxproj` (console, v143, stdcpp20, Unicode, static CRT)
- Engine: rea (Ghidra backend) drove the decompilation this session because all
  four idalib workers stayed busy with other tools for the whole run. The decompiles
  were cross-checked against the live binary output and the recovered format strings,
  and the result validates byte for byte on the ping paths.

## What it does

```
ICMP:    psping [-t|-n count[s]] [-i interval] [-w count] [-q] [-h [buckets|list]] [-l size[k]] [-6|-4] destination
TCP:     psping [-t|-n count[s]] [-i interval] [-w count] [-q] [-h [buckets|list]] [-6|-4] destination:port
latency: psping -l size[k|m] -n count[s] [-r] [-u] [-w count] [-f] [-h ...] [-6|-4] destination:port
bw:      psping -b -l size[k|m] -n count[s] [-r] [-u [target]] [-i io] [-w count] [-f] [-h ...] destination:port
server:  psping [-6|-4] [-f] -s address:port
```

A destination with no port runs ICMP ping. A `destination:port` with no request
size runs TCP connect ping. A request size together with a port selects a latency
or bandwidth test, and `-s` runs the server. `-accepteula` and `-nobanner` are the
standard Sysinternals switches. `-? [i|t|l|b]` prints the per-mode usage.

This reconstruction implements the ICMP and TCP ping paths in full. The latency,
bandwidth, UDP, and server engines are out of scope and are covered in the
departures section below.

## Reverse engineering findings

### Function map

| Address | Role |
|---------|------|
| `sub_14000AB70` | `main`: WSAStartup, stdin/stdout file-type probe, Ctrl handler, mode switch |
| `sub_1400078F0` | front end (version info, banner, `-nobanner` and `-accepteula` strip) |
| `sub_140009B60` | argument parser and mode resolution |
| `sub_1400096E0` | usage printer (mode selects ICMP, TCP, latency, or bandwidth help) |
| `sub_140004E60` | ICMP ping loop (`IcmpSendEcho` / `Icmp6SendEcho2`, QPC timing) |
| `sub_1400059B0` | TCP connect loop (`socket` / `bind` / async connect / `getsockname`) |
| `sub_1400066D0` | latency and bandwidth worker (modes 2 through 6) |
| `sub_1400043D0` / `sub_140004420` / `sub_1400044E0` | stats init, add one sample, print |
| `sub_140004B30` | histogram bucket builder |
| `sub_140004C90` / `sub_140004DA0` | histogram printer and the print-if-not-server wrapper |
| `sub_140008040` | parse a `host` or `host:port` endpoint |
| `sub_140008930` | print a labeled error (prefix plus error message) |

### Argument grammar (`sub_140009B60`)

Each switch dispatches on `toupper(letter) - '4'`. The recovered mapping is `-4`,
`-6`, `-?`, `-b`, `-f`, `-h`, `-i`, `-l`, `-n`, `-q`, `-r`, `-s`, `-t`, `-u`, `-w`.
A token that is not a switch is the destination, parsed by `sub_140008040`. The
index then steps twice, so the argument right after the destination is skipped
unread, and a second destination is a usage error. `-u`, `-i`, `-l`, `-n`, `-s`,
and `-w` consume the following argument. `-h` consumes the next argument only
when it is made of digits, dots and commas alone (`sub_140009630`). Its values
go into one sorted list shared by every `-h`, and `-h` with no spec adds the
default 20. See the 2026-11-22 cleanup pass below.

Numeric suffixes recovered from the parser:

- `-l size` takes `k` for kilobytes and `m` for megabytes, with an overflow guard.
- `-n count` takes `s`, `m`, or `h` to switch from a ping count to a duration in
  seconds, minutes, or hours.

Defaults recovered from the `.data` initializers: count 4, warmup unset (resolved
to 1 for ping and 5 for latency and bandwidth), interval unset (resolved to one
second), ICMP request size 32 with a 64000 cap, and the ICMP send timeout 5000 ms.
`-t` sets the count to infinite. `-i 0` selects the fast one-millisecond interval,
and any other interval is read in seconds and stored in milliseconds.

### Mode resolution (`sub_140009B60` tail)

The parser resolves the mode from the destination and the request size. A port
with no request size gives TCP ping. No port and no server gives ICMP ping. A
request size with a port gives latency when `-b` is absent and bandwidth when it
is present, with `-r` choosing the receive direction. `-s` with no destination
gives the server. The ICMP branch defaults the size to 32 and rejects a size over
64000 with `Request size must be < 64000`.

### ICMP ping loop (`sub_140004E60`)

The handle comes from `IcmpCreateFile` for IPv4 or `Icmp6CreateFile` for IPv6. The
loop waits on three objects, a stop event, a Ctrl-Break event, and a periodic
waitable timer set to the interval. A stop ends the loop, a break prints interim
statistics, and a timer tick sends one echo. The round trip is measured with
`QueryPerformanceCounter` around the send and scaled to milliseconds in single
precision, which is why the per-ping value carries sub-millisecond resolution that
the `IcmpSendEcho` round-trip field cannot give. Each tick increments the iteration
counter, and only ticks past the warmup count feed the statistics and the
histogram. The header line counts the warmup, so `-n 4` prints `5 iterations
(warmup 1)` and five reply lines while counting four.

Lines, exact:

```
Pinging %s with %d bytes of data:
%d iterations (warmup %d) ping test:
Reply from %s: %.2fms
Error pinging %s:
Request timed out.
```

### TCP connect loop (`sub_1400059B0`)

Each tick creates a socket, sets it non-blocking with `FIONBIO`, binds the source
endpoint, and connects with a timeout. On success `getsockname` reads the local
address and port for the line. The warmup iterations print a `(warmup)` marker and
are not counted. The per-ping line is two writes, the `Connecting to` prefix and
the `from` suffix.

Lines, exact:

```
TCP connect to %s:
Connecting to %s (warmup): from %s: %.2fms
Connecting to %s: from %s: %.2fms
```

### Statistics (`sub_1400044E0`)

The stats block is five 32-bit fields, sent, received, minimum, maximum, and sum.
The average is the sum over the received count, and the minimum, maximum, and sum
track received replies. The printed loss percentage is `(sent - received) * 100 / sent`.

```
  Sent = %d, Received = %d, Lost = %d (%d%% loss),
  Minimum = %.2fms, Maximum = %.2fms, Average = %.2fms
```

### Histogram (`sub_140004B30` and `sub_140004C90`)

A run with fewer than two samples prints `Not enough data for histogram`. Otherwise
the header `Latency\tCount` prints, then one row per bucket. The auto builder sets
the width to `(max - min) / (buckets - 1)`, places bucket `i` at `min + i * width`,
and counts each sample into bucket `(int)((sample - min) / width)`. The default
bucket count is 20, and `-h N` overrides it. A comma list such as `-h 0.01,0.05,1`
gives explicit upper bounds, and a trailing overflow bucket prints as `#INF`. The
first bucket label equals the minimum and the last equals the maximum.

## Reuse of the shared front end

`src/common/PsTools.h` is reused read only for the banner, the `-nobanner` and
`-accepteula` strip, and the EULA gate. PsPing carries its own argument grammar, so
the parser here is local and mirrors `sub_140009B60` rather than
`pstools::ParseCommandLine`. The error printer `pstools::PrintSystemError` backs the
resolver and ICMP error paths.

Implemented locally because they are not in the shared header:

- The ICMP and TCP ping loops, the statistics block, and the histogram.
- Endpoint parsing and resolution over `getaddrinfo`, and the numeric address
  formatting for the reply and connect lines.
- The waitable-timer pacing and the stop and break events.

## Deliberate departures and scope

- The latency and bandwidth engines (modes 2 through 5), the `-s` server, and UDP
  are out of scope. The task calls for the ICMP and TCP ping paths, their
  statistics, and the histogram, which are reproduced in full. The parser still
  resolves those other modes and the dispatcher reports a one-line notice for them
  on stderr rather than running a partial engine.
- Quiet mode (`-q`) suppresses the per-ping lines and shows a simple percentage
  meter. The original draws a wider scale decoration that is built character by
  character rather than from a single format string. The meter wording here is
  modelled and is not byte-for-byte, and this path is outside the validated set.
- The malformed-address error `...` is reported by the original as
  `The parameter is incorrect` because its own parser rejects the token before
  resolution, while this build resolves the token and reports `Host not found`. The
  common unknown-host case matches exactly.
- The interactive EULA dialog is replaced by the shared console gate, the same
  choice already made across the suite.

## Build

```
MSBuild src\PsPing\PsPing.vcxproj -p:Configuration=Debug   -p:Platform=x64 -m
MSBuild src\PsPing\PsPing.vcxproj -p:Configuration=Release -p:Platform=x64 -m
```

Both configurations build clean. The only compiler note is the shared `/Ob2`
versus `/Ob3` D9025 from `Directory.Build.targets`, common to every tool in the
tree. The project links `ws2_32.lib` and `iphlpapi.lib` as the original does, plus
`advapi32.lib` for the shared EULA registry gate.

## Validation

All runs on the local loopback only, original versus rebuild, stdout compared on the
same inputs after normalizing the volatile round-trip times and the ephemeral local
TCP port. The Release build was used for the diffs, and the Debug build was smoke
tested.

| Case | Result |
|------|--------|
| ICMP `-n 4 127.0.0.1` | framing byte-identical, Sent 4, Received 4, Lost 0, exit 0 |
| ICMP default count `127.0.0.1` | `5 iterations (warmup 1)`, Sent 4, matches |
| TCP `-n 4 127.0.0.1:<port>` (self-opened listener) | framing byte-identical, Sent 4, Received 4, Lost 0, exit 0 |
| ICMP `-n 6 -h 5` | header, five bucket rows, first label is the minimum and last is the maximum, counts sum to the sample count |
| custom `-h 0.1,0.5,1` | explicit bounds plus the `#INF` overflow row, structure matches |
| `-?`, `-? i`, `-? t`, `-? l`, `-? b` | each byte-identical |
| no-argument general help | byte-identical |
| banner (stderr) | byte-identical |
| line endings | CRLF, matches |
| unknown host `badhost.invalid` | stderr `Invalid destination address` plus `Host not found`, exit 127, matches |
| no destination, bad switch | usage, exit 127, matches |

The round-trip times and the ephemeral local port are the only differences on the
ping paths, and both are inherently per-run. No external host was contacted, the TCP
listener was a short-lived loopback listener opened for the test, and every process
and listener launched for validation was stopped afterward.

### Refactor re-validation (unit split)

The single `PsPing.cpp` was split into the `psping`-namespace unit headers above
with behaviour unchanged, free functions and globals made `inline`, the two
engine classes kept, and the result run through the repo `.clang-format`. After
the split both x64 configurations build clean, the `-?`, `-? i`, `-? t`, `-? l`,
and `-? b` help pages stay byte-identical to the original under `-nobanner`, and a
loopback `-n 2 127.0.0.1` run matches the original line for line apart from the
per-run round-trip values.

## Elevation

The manifest is `asInvoker`, as the original's. The ICMP and TCP ping paths need
no rights beyond a socket and `IcmpSendEcho2`. Every run here was unelevated.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the
copyright and company lines. Banner rows in the validation table above predate
that change. Every row run with `-nobanner` still holds.

## Review fix pass (2026-11-22)

Rows C-L4, B-M5, B-L3, D-H1, D-H4, D-M9 and T-M5 of the review.

- **Samples only for `-h` (C-L4).** The ICMP and TCP loops keep each round-trip
  time for the histogram only when `-h` was given, so `-t` without `-h` no longer
  grows a vector for as long as it runs. The statistics are unchanged.
- **Socket owner (B-L3).** The TCP connect socket is a `rews::UniqueResource` with
  a `closesocket` trait. `WsaScope` stays a class, it owns no handle.
- **Entry (B-M5).** `main` is `AnsiMain`, entered through `wmain` and
  `rews::RunAnsiMain`. Deliberate deviation: an argument the ANSI code page
  cannot hold exactly is refused with one line on stderr and exit 1.
- **Banner comment (D-M9).** The 3B wording in `PsPing.cpp`.

Validation, original against the rebuild with the times, ports and histogram
values masked: `-?`, `-x`, `-n 3 127.0.0.1`, `-n 3 -h 5 127.0.0.1`, a TCP ping to
a loopback listener, and `-h 127.0.0.1` read as a bucket list (usage, -1) match,
exit codes included. `tests\PsPingTests\regress.cases.psd1` holds the three usage
cases. Two differences found and left as they were, both older than this pass:

- `-q` prints `0%` and `100%` where the original redraws a line per ping, the
  modelled meter recorded under "Deliberate departures and scope".
- `-h` followed by a destination that starts with a digit, such as
  `127.0.0.1:47123`, takes it as a bucket list and prints usage, where the original
  pings it. `-h 5x` exits -1 silently in the original and runs in the recreation.
  The original's rule needs IDA (`sub_140009B60`), and there is no database for
  `psping64.exe` yet. Fixed in the cleanup pass below.

## Cleanup pass (2026-11-22, F3b): the `-h` rule (G8-2)

IDA on `psping64.exe` (database made in this pass): `sub_140009B60` case 20
(`H`), `sub_140009630`, the `std::list<float>` sort `sub_14000B700`, and the
histogram setup `sub_140008390`.

- **Spec rule.** The argument after `-h` is a spec only when it is not empty and
  every character is a digit, a dot or a comma. So `127.0.0.1:47123` and `5x`
  are not specs and stay for the next round, and `127.0.0.1` and `,` are.
  The rebuild took any argument that started with a digit or a dot.
- **Values.** A number is read with `%f` at the start and after each comma, and
  the read stops where no number starts. `1.5.5,2` gives 1.5 and 2, where the
  rebuild read 1.5, 0.5 and 2. A spec is consumed even when it holds no number.
- **One list.** Every `-h` adds to one list: the spec's values, or 20 with no
  spec. The list is sorted after each spec. One value whose `(int)` is 0
  (`-h 0`, `-h 0.5`) is a usage error. At the end one value is the bucket count,
  more are bucket bounds, and an empty list (`-h ,`) draws no histogram.
- **After the destination.** The destination branch steps the index once more
  than the switch branches, so the next argument is skipped. `psping 127.0.0.1
  -n 2` prints usage in the original (the `2` is a second destination), and
  `-n 3 127.0.0.1 -h` draws no histogram. The rebuild now does both.
- **Out-of-range count.** `(int)` of a value past `INT_MAX` is INT_MIN on x64
  (`cvttss2si`). `TruncateToInt` gives the same instead of leaving the cast
  undefined.

Visible changes, each now the original's: `-h <host:port>` pings,
`-h 5x` reports `Invalid destination address:` and exits -1, `-h 0.5` prints
usage, `-h ,` draws no histogram, the dotted list, and the skip after the
destination.

Observed, not changed (the histogram builder, outside the parser): with one
bucket (`-h 1`) the original prints a single `-nan(ind)` row and the rebuild
two rows, and with a count past `INT_MAX` the original prints 2^31 rows until
it is stopped, where the rebuild prints two. The rebuild's floor of two buckets
is older than this pass.

Validation: original against the HEAD build and the changed build through
quietrun, times, source ports and histogram rows masked, a loopback
`TcpListener` for the TCP cases. 15 cases, all identical to the original after
(10 differed before): `-h 127.0.0.1:<port>`, `-h 5x`, `-h 0`, `-h 0.5`, `-h ,`,
`-h 3,1`, `-h 1.5.5,2`, `-h 5 -h 127.0.0.1`, `-h` last, `-h 4`,
`-h 127.0.0.1`, a switch after the destination, an argument after it, two
destinations, and `-h -n 3 <host:port>`. Matrix 4 of 4 clean, hardening clean,
`PsPingTests` (new) 6 of 6, `regress.ps1 -Tool PsPing` 13 of 13 with seven new
masked ICMP and usage cases.