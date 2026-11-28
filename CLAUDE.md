# WinSysTools (rews): operating guide

Source-accurate C++20 recreations of 48 Windows utilities, 18 NirSoft and 30 Sysinternals, one Visual Studio project each under `src/`, reverse-engineered from the original binaries. `rews.sln` holds the NirSoft WTL tools and `sysinternals.sln` the Sysinternals GUI and console tools. Public repo `github.com/0xntpower/WinSysTools`, branch `main`.

The repo is public, and every guardrail below is written for a public repo. A push is published at once and copied by cloners and indexers within hours, so a mistake cannot be cleaned up quietly. No licence has been chosen yet, that choice is the user's.

The originals and the `.tools` launcher live outside this repo, in `%USERPROFILE%\ll_projects\rews\targets` and `%USERPROFILE%\ll_projects\rews\.tools`, and are never committed. Scripts reach the originals through the `REWS_TARGETS` environment variable.

Read this first, then the living documents it points to. It captures the workflow and the hard-won lessons so a fresh session repeats what works instead of relearning it.

## Sources of truth
- `ARCHITECTURE.md`: the three tool families, the shared units in `src/common`, the build policy, the test layout and the elevation map.
- `analysis/RECONSTRUCTION-GUIDE.md`: the per-tool pipeline, conventions and gotchas. Read it before building or changing any tool.
- `analysis/<Tool>.md`: per-tool reverse-engineering notes, validation evidence and the tool's deviations.
- `tests/README.md`: every test lane and how to add a case.
- `CHANGELOG.md`: cross-cutting changes and the deviation index.
- The auto-memory `project-rews-nirsoft-recreations.md`: live status and next actions.

## Workflow that works
- Reverse engineer with the **IDA idalib MCP** as the primary decompiler and **rea** (Ghidra backend) as a cross-check. IDA decompiles, rea verifies.
- Drive one tool end to end per worker: RE, then implement, then build, then validate. Scale with parallel subagents, each tool independent, each briefed to read the guide.
- Build with the **VS 2022 17.14 MSBuild**, PlatformToolset **v143**, found through `vswhere` (Quick reference). The ATL facts are stated once, in the README Prerequisites: VS 2022's 14.44 has ATL, a VS 2026 install has it only for v145. A wrong MSBuild stops early with "ATL is missing for toolset ...". Build from PowerShell.
- WTL 10.0.10320 is vendored in `third_party/wtl/include` and reached through `$(WtlIncludeDir)`. Nothing to install.
- The build policy lives in `Directory.Build.props` and `Directory.Build.targets` and applies to every project and every configuration: `/W4 /WX /permissive- /sdl`, and ASLR, DEP, CET and System32-only dependent loading in Debug and Release alike. No per-project opt-out is left (`RewsPermissive`, `RewsCrtDeprecated`, `RewsDisableWarnings`). Do not set compiler, linker or mitigation flags per project, and do not add an opt-out back. Fix the code instead.

## Hard-won wisdom (do not relearn these)
- **Dark toolbar.** The comctl32 v6 tools draw a dark themed toolbar band on a dark-mode system, and `PinToLightMode` does NOT reach the toolbar. Each v6 frame needs the three-edit fix from the guide: `PinToolbarLight` after the toolbar is made, then the `WM_ERASEBKGND` handler and its message-map entry, which a frame can take from `rews::LightToolbarFrame` instead. MIMEView is the one exception, classic controls with no v6 manifest.
- **Stale binaries mislead.** Tools carry one or both platforms, each with Debug and Release. Check the `.vcxproj` before claiming a configuration was built. After any change to a shared header rebuild **every** configuration (`tests\build-matrix.ps1`), or you verify a stale build and draw the wrong conclusion. A single second-hand screenshot is not proof. Capture the live result and check it with real pixels.
- **Window geometry.** Pass the original's `CreateWindowEx` rect to `CreateEx`. A tool that starts with `CW_USEDEFAULT` keeps the WTL default.
- **Validation is first class.** A tool is done when its output on populated synthetic input is byte-identical to the original's (the `/s` export for the GUI tools, stdout, stderr and the exit code for the console tools), its window geometry matches with the config cleared, every decoder passes a known-answer vector from outside the code, and its toolbar child window reads 240,240,240. A match on empty output is a framing check, not validation. `tests\run-tests.ps1` runs the unit tests and the shipped `/selftest` checks, `tests\regress.ps1` diffs original against rebuild when `REWS_TARGETS` is set. A visible change the original does not make needs a dated "Deliberate deviation" entry in the tool's note.
- **No visible windows.** The user works at this desktop. Launch every program you built, every original and every test binary through quietrun (`tests\tools\quietrun`, built and called by `Invoke-Quiet` in `tests\common\TestKit.ps1`). It runs the program on a hidden desktop with no console, stdin from NUL and crash dialogs suppressed, kills it at the timeout, and prints every message box it dismissed as a `[quietrun] dialog:` line. Any dialog line or a timeout (exit 258) is a finding. GUI checks run on that same hidden desktop. Never use `Start-Process`, `cmd /c start`, `powershell -File` as a child, `explorer`, `notepad`, a browser or `ShellExecute` of a document. Run Debug builds only through quietrun, since their CRT assertion boxes wait for a click.
- **Admin tools.** The requireAdministrator tools (Autologon, FileTypesMan, PreviousFilesRecovery, RAMMap, ShadowCopyView, smsniff, SniffPass) start with no UAC prompt through `launch-elevated.ps1` in the `.tools` folder, which hands the request to the `RewsElevatedLaunch` scheduled task. Its broker and request file are user-writable today, so any process running as this user can get admin through it. A locked broker is staged beside it (`setup-elevated-launcher.ps1`) but not installed. Installing it, dropping the task for the VM lane, or taking one UAC prompt per run is the user's decision. Until then use it only for a tool that cannot run without admin rights, one run at a time (`Invoke-RewsElevated` in `TestKit.ps1` takes the lock), and never trigger a UAC prompt. The dark-toolbar fix holds elevated too.
- **VM lane.** PsShutdown, LiveKd, the junction cases and the sensitive tools on seeded data belong in the Hyper-V VM `WinLab Clean Baseline - (14/03/2026 - 19:52:45)`, driven through the hyperv MCP with a checkpoint taken first and restored after. The VM is unusable at the moment because its current disk is missing, so those cases wait until it is repaired.

## Guardrails
- **No self-credit or co-author lines in commits.** Commit messages and docs use a plain, direct voice. A `humanize` hook rejects any Markdown, C++ comment or commit message that contains a semicolon character, an em dash, a section sign or a few flagged words. Avoid them in those places. Normal code may use semicolons.
- **Do not commit the originals** (freeware and EULA terms), and keep the `.tools` launcher scripts out of the repo.
- **Sensitive data.** ProductKeyScanner surfaces real product keys, CredentialsFileView real credentials, VNCPassView and rdpv real passwords, the sniffers real passwords, OutlookAttachView real mail. Never open, capture, log, screenshot or transmit real secrets or personal data. Validate parsers against synthetic or known vectors, and crop any screenshot to the top strip. Never paste a decoded secret, key, password or mail field into a note. Mask it the way `analysis/PsInfo.md` masks the owner.
- **The repo guard.** `tests\check-sensitive.ps1` fails on exports, captures, dumps, binaries, product keys not on `tests\allowed-keys.sha256`, DPAPI or RDP password blobs and absolute user-profile paths in the index. CI runs it on every push, and the hooks in `.githooks` run it when `core.hooksPath` points there. Write paths as `%USERPROFILE%\...` or repo-relative, never with a drive and the Users folder.
- **Match the original exactly** on window geometry, toolbar look, light mode, manifest and data format. Where the original has a defect such as a fixed-buffer truncation, the recreation may keep full fidelity instead and note it.
- **CI.** `.github/workflows/ci.yml` runs the guard, the build matrix with the hardening check and the non-elevated test lane on `windows-2022`. The originals, VM and elevated lanes stay local. No self-hosted runner while the repo is public.

## Incident: a real secret, a capture or an original was committed
1. Stop. Push nothing more on top. If the commit is not pushed yet, `git reset --soft HEAD~1`, unstage the file and stop here.
2. Contain first. Rotate what can be rotated before touching history: change the password, revoke the token, re-arm the product key, tell the mailbox owner. A rewrite never recalls copies already cloned.
3. Decide visibility with the user. For a real secret, making the repo private while cleaning up is one command: `gh repo edit 0xntpower/WinSysTools --visibility private --accept-visibility-change-consequences`.
4. Disable the `main` ruleset for the duration, if one exists.
5. Rewrite in a fresh mirror clone with git-filter-repo 2.47 or later: `git clone --mirror https://github.com/0xntpower/WinSysTools.git rews-clean.git`, then `git -C rews-clean.git filter-repo --sensitive-data-removal --invert-paths --path <file>`, or `--replace-text <patterns.txt>` for a value inside a tracked file.
6. Push with `git -C rews-clean.git push --force --mirror origin`. Pushes to `refs/pull` fail, which is expected.
7. Contact GitHub Support with the repo name, the number of affected pull requests and the first changed commits from the filter-repo output. Ask for cached views to be removed and for server-side garbage collection. Old SHAs stay fetchable until Support acts.
8. Delete Actions runs, artifacts and caches that could hold the data (`gh run list` piped to `gh run delete`, and `gh cache delete --all`).
9. Re-clone every working copy, including the clone at `%USERPROFILE%\ll_projects\rews`. An old clone pushed again restores the data.
10. Re-enable the ruleset, add the pattern to `tests\check-sensitive.ps1`, and write a dated note saying what leaked, for how long, and what was rotated.

## Code quality: HRC v1.1, applied gently
The house bar is **HRC v1.1**, the High-Reliability C++ standard at `%USERPROFILE%\ll_projects\DriverForge\docs\HRC_Standard_v1.1\HRC_STANDARD.md`. Treat it as the aspiration for new and changed code, applied through its own Engineering Discipline section (section 18): minimum viable change, surgical edits, match the existing patterns. The current rews code already lines up with much of it: Allman braces, RAII throughout, smart pointers, PascalCase functions.

On code you write or touch, honour the cheap high-value rules: RAII for every resource, smart pointers with no raw owning `new` or `delete`, `nullptr` over NULL, initialize every variable, `static_cast` over C-style casts, `[[nodiscard]]` on results and status returns, a check on every OS and API call, const-correctness, `enum class`, named `constexpr` for magic numbers, and no unbounded C string functions. Reach for the shared units in `src/common` (listed in `ARCHITECTURE.md`) before writing another copy. The standard numbers each rule if you want the detail.

Keep it a guiding line, not a gate. Do NOT retroactively reformat the finished tools to the HRC naming rules (member trailing underscore, kPascalCase constants). That churn fights the surgical-change rule and is out of scope. Adopt the naming and the mechanical backing (the HRC `.clang-format` Allman config and the `.clang-tidy` baseline, recipe in the guide) only when a tool is rebuilt anyway, or as a separate pass the user asks for. The kernel-mode section does not apply here, these are user-mode tools.

## Quick reference
- MSBuild: `& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -version '[17.14,18.0)' -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 Microsoft.VisualStudio.Component.VC.ATL -find 'MSBuild\Current\Bin\MSBuild.exe'`
- Build one config: `& $msbuild src\<Tool>\<Tool>.vcxproj /p:Configuration=Release /p:Platform=x64 /m`
- Every config of one tool, warnings as failures, hardening checked: `& .\tests\build-matrix.ps1 -Only <Tool>`
- Tests: `& .\tests\run-tests.ps1 -Only <Tool>Tests`, then `& .\tests\regress.ps1 -Tool <Tool>` with `REWS_TARGETS` set
- Repo guard: `& .\tests\check-sensitive.ps1`
- Elevated launch, in process: `& "$env:USERPROFILE\ll_projects\rews\.tools\launch-elevated.ps1" -Exe <full path> -ToolArgs @('/scomma', '<file under %TEMP%>')`
- rea CLI: `%APPDATA%\npm\rea.cmd`
