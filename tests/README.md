# tests

The test layer for the rews recreations. Nothing here changes a shipped binary or a tool's command line. Every program a script starts runs through quietrun on a hidden desktop, every output lands under `%TEMP%`, and every input is synthetic.

## Layout

| Path | What it is |
|---|---|
| `Directory.Build.props`, `Directory.Build.targets` | Import the root policy explicitly, then add the test policy: `/W4 /WX /permissive- /sdl`, C++20, `tests\common` and `src\` on the include path, outputs under `%TEMP%\rews-tests`, and the `Asan` and `Analyze` configurations. The `RewsPermissive`, `RewsCrtDeprecated` and `RewsDisableWarnings` opt-outs never apply here. |
| `common\check.h` | `CHECK`, `NOTE`, `rews::test::Report`, `RunChild`, `QuoteArg`, `SelfPath` |
| `common\GuardedBuffer.h` | bytes flush against a no-access page, so an overread faults |
| `common\TempDir.h` | a temp folder removed on scope exit, `ReadAll`, `WriteAll`, `FixturePath` |
| `common\Oracles.h` | Windows' own DES (CNG), Base64 (CryptStringToBinaryA) and DPAPI (an mstsc-style seal) as outside oracles |
| `common\ExportChecks.h` | the hostile sentinel set and strict XML, JSON, CSV-formula and cp1252 checks for export tests |
| `common\ExportChecks.ps1` | the same checks for export files a tool binary wrote |
| `common\TestKit.ps1` | PowerShell helpers: MSBuild lookup, incremental builds, `Invoke-Quiet`, `Invoke-RewsElevated` |
| `tools\quietrun\` | the runner, vendored with its project |
| `FrameworkTests\` | self-test of everything in `common\` against outside answers |
| `<Tool>Tests\` | one test project per tool, owned by the tool's group. `VNCPassViewTests\` is the template. |
| `run-tests.ps1` | builds and runs every test project, the shipped `/selftest` smoke checks and every `<Tool>Tests\integration.ps1` |
| `regress.ps1`, `regress.cases.psd1` | original against rebuild on the same input, when `REWS_TARGETS` is set |
| `integration\PipeSquat\` | `squat.exe` and `pipe-squat.ps1`, the helper-pipe squatter |
| `integration\DllPlant\` | `marker.dll`, `loadprobe.exe` and `dll-plant.ps1`, the planted-DLL harness |
| `gui\uiprobe\`, `gui\ui-loop.ps1`, `gui\ui.cases.psd1` | window geometry and toolbar colour, original against rebuild |
| `perf\` | the Release-only lane: `Perf.ps1` (`Assert-Release`, `Measure-Median`), `run-perf.ps1`, budgets beside each probe |
| `run-tidy.ps1` | clang-tidy with the repo `.clang-tidy` |
| `seeds\` | throwaway harnesses from earlier fixes, kept for the groups to turn into tests. Not built. |
| `build-matrix.ps1`, `check-hardening.ps1`, `check-sensitive.ps1` | the build and repo gates (F0a) |

## Running

All commands run from a PowerShell 7 prompt, in process (`& .\tests\run-tests.ps1`). Each prints one `PASS` or `FAIL` line per item and exits 1 on any failure.

| Command | Needs | Time here |
|---|---|---|
| `tests\run-tests.ps1` | VS 2022 17.14 with v143 and ATL | about 1 minute from cold |
| `tests\run-tests.ps1 -Elevated` | the elevated launcher (smsniff and SniffPass `/selftest`) | adds a few seconds per tool |
| `tests\regress.ps1` | `REWS_TARGETS` pointing at the originals, otherwise one SKIP line and exit 0 | under 30 seconds |
| `tests\gui\ui-loop.ps1` | the originals for the comparison, otherwise rebuild only | about 20 seconds |
| `tests\integration\PipeSquat\pipe-squat.ps1 -SelfTest` | nothing | seconds |
| `tests\integration\DllPlant\dll-plant.ps1 -SelfTest` | nothing | seconds |
| `tests\perf\run-perf.ps1` | Release builds only, enforced | per probe |
| `tests\run-tidy.ps1` | the C++ Clang tools component | about 3 minutes |

Useful switches: `run-tests.ps1 -Only VNCPassViewTests -Configs 'Debug|x64'`, `regress.ps1 -Tool Strings -NoBuild`, `ui-loop.ps1 -Case officeins`, `run-tidy.ps1 -Tool smsniff`.

The pre-push hook runs `regress.ps1` when `REWS_TARGETS` is set. The originals, the VM (`WinLab Clean Baseline - (14/03/2026 - 19:52:45)`, see below) and the elevated lanes stay local.

## Rules for anything added here

- Launch programs only through `Invoke-Quiet` (or `squat.exe` and `uiprobe.exe`, which themselves run under quietrun). Never `Start-Process`. A dialog or a timeout is a failure.
- Inputs are synthetic. Sensitive tools (ProductKeyScanner, CredentialsFileView, VNCPassView, rdpv, SniffPass, smsniff, OutlookAttachView) are tested through their parsers on fixtures. A regress case for one of them seeds an invented value and lists every real location under `RequireAbsent`, so it is skipped when real data exists.
- Fixtures live in `tests\fixtures\<kind>\`. `check-sensitive.ps1` exempts that folder, so review every fixture by hand before committing it. Anywhere else `.gitignore` drops `.cfg` and `.txt` files without a word, so the test passes on the machine that made the fixture and fails on every clean checkout, CI included.
- Name test sources `<Tool>Tests*.cpp`. A test file with the same name as a tool file would overwrite its object file.

## Adding a test project for a tool

1. Copy `tests\VNCPassViewTests\` to `tests\<Tool>Tests\` and rename both files to `<Tool>Tests.vcxproj` and `<Tool>Tests.cpp`.
2. In the project, set a new `ProjectGuid`, keep the configurations the tool builds on (drop the Win32 pair for an x64-only tool), put the tool's own defines in `PreprocessorDefinitions`, and list the tool's files as `<ClCompile Include="$(RewsSrcDir)<Tool>\File.cpp" />`.
3. A tool file that reads display strings from its resources needs the tool's `.rc` too: add `<ResourceCompile Include="$(RewsSrcDir)<Tool>\res\<Tool>.rc" />` and set `GenerateManifest` false in a `PropertyGroup`, so the tool's manifest is the only one (T-M2).
4. Include headers as `"<Tool>/File.h"` and the helpers as `"check.h"`, `"GuardedBuffer.h"` and so on. End `main` with `return rews::test::Report("<Tool>Tests")`.
5. Run `tests\run-tests.ps1 -Only <Tool>Tests`. Discovery finds the project by its folder name, so no shared file changes.

What to put in it, from the 3A plan:

- Decoders: known answers from outside the code and a differential against `Oracles.h`, as `VNCPassViewTests.cpp` does for DES.
- Untrusted parsers: hostile inputs on `GuardedBuffer`, random tails and mutations. The `Asan` configuration runs the same code under AddressSanitizer.
- Exports (T-H5): call the tool's `WriteReport` or `BuildReport` with records whose text fields carry each `rews::exports::kHostile` string, write every format to a `TempDir`, then check `HasRawMarkup` is false, `XmlParsesStrictly` and `JsonParsesStrictly` are true for those formats, `CsvFormulaCells` is empty once the formula prefix is opted in, and the ANSI mode output holds no `<x-inj` under cp1252 (`AnsiCodePageIs1252` says whether the box is in that code page, `NarrowAnsi` shows what best fit does).
- Config round trip (T-M9): capture a config written by the original into `tests\fixtures\cfg\<Tool>_original.<ext>` (run a copy of the original from a fresh folder through quietrun, with only invented settings), then load it through the tool's `Config.h`, check the values, save it to a `TempDir` and compare the bytes with `ReadAll(FixturePath(L"cfg\\<Tool>_original.<ext>"))`.
- A test may start its own exe as a child (`RunChild(QuoteArg(SelfPath()) + L" --mode")`) to check that something faults or hangs without taking the test down. `FrameworkTests.cpp` shows both.

## Adding a regress case

1. Create `tests\<Tool>Tests\regress.cases.psd1` with `@{ Normalize = @{ }  Cases = @( ... ) }`. The format of each case is in the header of `tests\regress.cases.psd1`, which holds the shipped examples (Strings on a seeded window-edge file, Coreinfo, MIMEView, VNCPassView with the synthetic TightVNC value).
2. Machine-independent cases first: usage text, banner with `-nobanner`, a bad switch, `-?`, a missing argument. Then the cases already written in the tool's analysis note.
3. Output that depends on the run (paths, times, ids) gets a rule in the tool's `Normalize` table: a .NET regex `Pattern` and its `Replace`, applied to both sides. The exe path, its file name and the work folder are normalised already.
4. Run `$env:REWS_TARGETS = '<folder with the originals>'` then `tests\regress.ps1 -Tool <Tool>`. A difference prints the first differing line. Fix it, or record a dated deviation in `analysis\<Tool>.md` and add a rule that names it.

## Adding other cases

- GUI frame: `tests\<Tool>Tests\ui.cases.psd1`, format in the header of `tests\gui\ui-loop.ps1`.
- Squatter or planted DLL: `tests\<Tool>Tests\integration.ps1` that calls `..\integration\PipeSquat\pipe-squat.ps1` or `..\integration\DllPlant\dll-plant.ps1` with the tool and the case, takes `-Root` and `-Elevated`, and ends with `exit 0` or `exit 1`. `run-tests.ps1` runs it. Cases that need elevation run only when `-Elevated` is passed. PsShutdown, LiveKd and junction cases belong in the Hyper-V VM `WinLab Clean Baseline - (14/03/2026 - 19:52:45)` (the CLAUDE.md files call it WinLab). That VM is unusable until its missing disk is repaired, so those cases stay unrun for now.
- Performance probe: `tests\<Tool>Tests\perf\<probe>.ps1` plus `<probe>.budget.psd1`, format in the header of `tests\perf\run-perf.ps1`. Count calls where the claim is structural, time only where the claim is about time, and call `Assert-Release` on what you measure.

## Seeds

| File | For | Row |
|---|---|---|
| `seeds\ProcessExplorer\FindProbe.*` | ProcessExplorerTests, the Find snapshot count | G1 T-H6, T-M12 |
| `seeds\OutlookAttachView\SafeNames.cpp` | OutlookAttachViewTests, hostile attachment names | G3 T-H3 |
| `seeds\smsniff\NpcapLoad.cpp` | where Npcap loads from after `HardenDllSearch()` | G3 I-9, D-M12 |
| `seeds\LiveKd\Discover.cpp` | the `kd.exe` discovery probe | G8 T-H3 |

The 3A proof-of-concept tests for ProductKeyScanner, SniffPass, smsniff, rdpv and CredentialsFileView are in the review folder (`.full-review\raw\3A-poc\poc\`) until the groups move them into their `<Tool>Tests` projects.
