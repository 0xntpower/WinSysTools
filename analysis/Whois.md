# Whois

Console recreation of the Sysinternals **Whois** utility (v1.21), a WHOIS client
over TCP port 43. Source at `src/Whois/Whois.cpp`, project `src/Whois/Whois.vcxproj`.
Original at `targets/sysinternals/whois64.exe` (x64, PDB `whois64.pdb`).

This is a CLI console app, not a WTL GUI tool, and not a PsTool.

## Engines

IDA idalib was unavailable during this session (all four worker slots held by
other binaries), so the reverse engineering ran on **rea** (Ghidra 12.1.2 backend)
for the clean pseudocode plus local **radare2 6.1.6** for xrefs, the data tables,
and the short helper routines. Snapshot at `analysis/snapshots/whois.snap`.

## What it does

Given a domain name, the tool queries an initial WHOIS server over port 43,
reads the raw response, extracts a referral to the next server from that
response, and repeats until the chain ends. Each query sends `<name>\r\n` and
reads to connection close.

## Key functions

| Address | Role |
|---------|------|
| `0x1400033a0` | `main`: EULA and banner gate, argument parse, domain normalization, server selection, referral loop |
| `0x1400031e0` | connect and query: `gethostbyname`, TCP `connect` to port 43, `send`, `recv` loop into a growing buffer |
| `0x1400031a0` | usage printer, returns 1 |
| `0x140003120` | Winsock error printer, `FormatMessageA` over `WSAGetLastError` to stderr |
| `0x140001050` | banner, scans argv for `-nobanner` or `/nobanner`, prints the version banner to stderr |
| `0x140002220` | EULA check over `HKCU\Software\Sysinternals\Whois`, value `EulaAccepted` |

## Protocol (`0x1400031e0`)

1. Print `Connecting to %s...` to stdout.
2. `gethostbyname(server)`, build `sockaddr_in` with `sin_port = htons(43)`
   (the original uses `lea ecx, [rbp+0x29]` with `rbp = 2`, which is 43).
3. `socket`, `connect`, `send(query)`, then a `recv` loop in 0x1000-byte chunks
   appended to a reallocating buffer that is null terminated.
4. Return success when any data arrived. Any failure prints the Winsock error
   and returns false, which ends the run with exit code 0.

## Server selection and query

- First positional is the domain and must contain a dot, else usage. Second
  positional is an explicit server. A third positional is usage.
- If the domain parses as a dotted quad with `sscanf("%d.%d.%d.%d")`, the tool
  reverse resolves it with `gethostbyaddr` and uses the host name.
- The name is uppercased. The last label is matched against a 7-entry table at
  `0x140078190`: `COM ORG NET BIZ GOV EDU INFO`. For those known gTLDs the input
  is reduced to its registrable two labels, so a host or subdomain is stripped.
  ccTLD and unknown inputs are queried whole.
- Server, when no explicit server is given, is `<TLD>.whois-servers.net`.
- Query is `<name>/e\r\n` when the TLD is `JP` and not a known gTLD, else
  `<name>\r\n`. The `/e` requests English output from the Japanese registry.

## Referral following (`main`)

For each response, in order:

1. If it contains `To single out one record`, re-query the same server with
   `=<name>\r\n` (the Verisign exact-match form).
2. Else if it contains `No match`, print `No whois information found.` and stop.
3. Else search for the next-server marker, in this order: the `Whois Server: `
   that follows a `Domain Name: <name>` line, then `WHOIS Server:`, then
   `domain:`, then `Domain ID:`, then `Registrant:`, and finally the whole
   response as a fallback.

The next server is read as marker position plus a fixed 14 bytes, up to the
newline. That fixed offset is what lands on the value in both the
`Whois Server: ` and the `domain:` with padding layouts. The loop stops when
the referral points back to the current server with a plain-domain query, which
prevents an endless loop.

Output routing: the connect line, the server banner, the response bodies, and
the usage all go to stdout. The startup banner and the Winsock error go to
stderr. In verbose mode each hop prints `Server %s returned the following for %s`
and the full body. In non-verbose mode each hop prints the body from the marker
only, which is why the comment header lines above the referral are dropped.

## Known quirks reproduced

- The `domain:` marker plus the fixed plus-14 offset makes the IANA record for a
  domain like `example.com` resolve the domain name itself as the next server,
  so the final hop connects to the domain and times out. The rebuild reproduces
  this exactly.
- A `.jp` query returns a block of English notice lines, and the same marker
  logic mis-reads one of those lines as the next server. The rebuild reproduces
  the identical garbled next-hop.

## Build

v143, stdcpp20, Console, Unicode, static CRT, links `ws2_32` and `advapi32`.
Release hardening and optimization come from `Directory.Build.targets`, not set
per project. Built from PowerShell with VS 2022 Community MSBuild.

- Debug x64: clean, `src/Whois/x64/Debug/Whois.exe`.
- Release x64: clean apart from the shared `/Ob2` to `/Ob3` override warning that
  every tool in the tree gets, `src/Whois/x64/Release/Whois.exe`.

## Validation

The data source is live and every response carries volatile fields such as query
timestamps, and the final hops depend on live network reachability, so a full
byte diff is not the goal. Validation is **structural plus referral-chain
parity**, run against `whois64.exe` on the same inputs. No registrant data is
recorded here.

Byte-identical, including exit codes:

- No arguments: banner on stderr and usage on stdout both identical.
- `/?` usage identical on both streams.
- `-nobanner /?`: banner suppressed, usage identical.
- Too many positionals: usage identical.
- Single-label domain with no dot: usage identical.

Referral chain parity on the stable query `example.com` under `-v`:

```
Connecting to COM.whois-servers.net...
Server COM.whois-servers.net returned the following for EXAMPLE.COM
Connecting to whois.iana.org...
Server whois.iana.org returned the following for EXAMPLE.COM
Connecting to EXAMPLE.COM...
```

The rebuild produced the identical sequence of servers at the identical line
positions, and the identical Winsock timeout message on stderr for the final
hop.

Body printing parity on `example.com`, both verbose and non-verbose: the full
outputs matched the original byte for byte except for the single registry
`Last update of whois database` timestamp line, which advances a few seconds
between the two runs. Sizes matched (3873 bytes verbose, 3530 non-verbose).

`.jp` path parity: `-v example.jp` built the `EXAMPLE.JP/e` query and produced
the identical chain and the identical mis-parsed next hop, confirming the `/e`
branch and the referral quirk bug for bug.

## Deliberate improvements

The original uses fixed 112-byte name and server buffers. The rebuild uses
`std::string` throughout, so an over-long input keeps full fidelity instead of
truncating. The referral extraction keeps the original's fixed plus-14 offset so
chain behavior matches.

## Elevation

The manifest is `asInvoker`, as the original's. Whois needs no rights beyond an
outbound TCP connection, and every validation run here was unelevated.

## Recreation credit (2026-11-18)

Banner lines two and three now carry the recreation credit in place of the
copyright and company lines. Banner rows in the validation table above predate
that change. Every row run with `-nobanner` still holds.

## Review fix pass (2026-11-22)

Rows S-M11, T-M6, B-L6, B-M2, S-L8, A-M3, B-M5, B-L3, T-H6 and F0a-7 of the review.

### What changed

- **Limits on what a server can make the tool do (S-M11).** A chain follows at
  most eight referrals after the first query and never revisits a server
  (compared case-insensitively), a read gives up after 15 s of silence with the
  Winsock timeout message on stderr, and one reply keeps at most 1 MiB. A chain
  that hits a limit ends the way a server that refers to itself ends: the last
  reply is printed (without `-v`) and the exit code is 0.
- **Name resolution (B-L6, B-M2).** `getaddrinfo` with `AF_UNSPEC` replaces
  `gethostbyname`, and each address is tried in turn. The reverse lookup of a
  dotted quad uses `getnameinfo` with `NI_NAMEREQD`, the address parsed by
  `RtlIpv4StringToAddressA` in its loose mode so the octal and hex forms
  `inet_addr` took still work. `sscanf_s` replaces `sscanf`. The
  `RewsCrtDeprecated` opt-out, which also carried the Winsock deprecation define,
  is gone. The ANSI `getaddrinfo` is used rather than `GetAddrInfoW` because the
  names come from ANSI `argv` and ANSI replies.
- **Error text.** A failed `connect` reports its own error (the failed socket's
  close used to overwrite it with "The operation completed successfully."), and
  an address with no name reports `WSANO_DATA` as `gethostbyaddr` did.
  `PrintWsaError` drops the CRs of the system text, so stderr carries CRLF as the
  original's does instead of CR CR LF, which the old rebuild wrote.
- **Handles (B-L3).** The socket is a `rews::UniqueResource` with a local
  `closesocket` trait. `WinsockScope` stays a class, it owns no handle.
- **EULA (A-M3).** `common\Eula.h` with the original's data:
  `HKCU\Software\Sysinternals\Whois` only, a nonzero REG_DWORD, written on every
  accepted run, the console notice on stderr.
- **Entry (B-M5).** `main` is `AnsiMain`, entered through `wmain`.

### Deliberate deviations

1. **Referral and size limits (S-M11).** Against an A to B to A referral loop the
   original never stops (4,311 queries in 12 s on loopback), and against a reply
   that keeps asking to single out one record it re-queries forever. Against a
   server that accepts and never answers it waits forever. The rebuild stops
   after two queries, after nine, and after 15 s. A reply over 1 MiB is cut there.
   No real chain comes near these limits: `-v example.com` against the live
   servers printed the same 3,873 bytes as the original, timestamps aside.
2. **C0 controls (S-L8).** Reply text, and the server names and queries echoed
   from it, print a C0 control other than tab, CR and LF as `.`. The original
   writes them raw, checked 2026-11-22 against a fake server that sent ESC and BEL.
3. **Unrepresentable arguments (B-M5).** An argument the ANSI code page cannot hold
   exactly is refused with one line on stderr and exit 1.

### Validation

Fake WHOIS servers on 127.0.0.x port 43 (`tests\WhoisTests\WhoisFake.ps1`,
invented replies, registry replies in upper case):

| Case | Original | After |
|------|----------|-------|
| registry to registrar chain, with and without `-v` | exit 0 | identical stdout and stderr |
| `No match` reply | exit 0 | identical |
| connection refused (127.0.0.250) | exit 0 | identical (the old rebuild printed "The operation completed successfully.") |
| unknown host | exit 0 | identical (the old rebuild ended the message in CR CR LF) |
| reverse lookup of 192.0.2.1 and 10.254.254.254 | exit 0 | identical |
| usage, `/?`, three positionals, no dot, `-x` | exit 1 | identical |
| A to B to A loop | never exits | two queries, exit 0 |
| "To single out one record" forever | never exits | nine queries, exit 0 |
| silent server | never exits | the timeout message after 15 s, exit 0 |
| 2 MiB reply | never exits (the server then stalls) | 1 MiB kept, exit 0 |
| ESC and BEL in a reply | raw | `.` |
| live `-v example.com` | 3,873 bytes | 3,873 bytes, same lines but the registry timestamp, same stderr |

`tests\WhoisTests\integration.ps1` runs the fake-server cases above, against the
original too when `REWS_TARGETS` is set. `regress.cases.psd1` holds the usage
cases. The perf probe times the loop (0.3 s), the single-out loop (0.3 s) and the
silent server (15.2 s).