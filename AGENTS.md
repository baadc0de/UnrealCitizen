# UnrealCitizen — agent instructions

Read with `docs/02-implementation-plan.md` (what we are building and in which
order) and `vendor/StarBreaker/AGENTS.md` (upstream engineering rules, which we
inherit for all Rust that touches the vendored crates).

## Layout

- `vendor/StarBreaker/` — upstream toolkit, **git submodule, pinned**. Our patches
  go on branches named `scviewer/<topic>` inside the submodule and are upstreamed
  (WP-D1). Never edit it without a branch; never commit `Co-Authored-By` trailers
  inside the submodule (upstream rule). The superproject follows this repo's rules.
- `crates/` — our Rust (`scviewer-core`, `scviewer-cli`, `scbridge-ffi`), and from the persistent-universe pivot (D20,
  `docs/04-persistent-universe.md`) the deterministic core: `uc-pack` (the simulation pack format), `uc-rules` (the
  rules), `ucsim` (the session and its C ABI), `uc-conformance` (the corpus and the gates' rules side), `uc-bot`,
  `uc-world-walk`, and `uc-core` and `uc-protocol`, copied from Orrery. The numbers these allocate (section kinds,
  commands, capability bits, versions): `docs/pu/allocations.md`.
- The repository (GitHub `baadc0de/UnrealCitizen`, formerly `SC_UE_ModelViewer`) is split into the
  StarBreaker core, the viewer and the UnrealCitizen game: `docs/work-packages/WP-O1-unrealcitizen-split.md`.
- `plugins/SCBridge/` — the shared Unreal plugin: Runtime module (ships and places, doors and panels, player, HUD, RPC
  harness, the viewer shell and its extension points `SCViewerShell.h` / `SCRpcExtension.h`, the archive and importer
  interfaces `SCArchive.h` / `SCImport.h`). No archive library: a packaged game ships it alone. It never depends on game code.
- `plugins/SCBridgeImport/` — importing from the archive: module `SCBridgeImport` (FFI client, package reader, import
  job and importers, processed caches, Ogg decoder, the tests that import), `SCBridgeFx` (effects build, editor),
  `ThirdParty/SCBridgeLib`. The viewer enables it; the game in editor targets only.
- `viewer/` — the viewer Unreal project (`SCViewer.uproject`; game-mode app, Viewer level), its `scripts/`
  (RPC driver in `viewer/scripts/rpc/`, `Start-SCViewer -Game` launches UnrealCitizen) and `verification/` records.
- `game/` — the UnrealCitizen Unreal project (`UnrealCitizen.uproject`): module `UnrealCitizen` (cargo, mobiGlas,
  Ship Link, Garage, music, their RPC routes; registers them with the shell), editor module `UnrealCitizenEditor`
  (cooking, Keep as assets), `Config/Cargo`, `scripts/` (cooks, packaging). Build target `UnrealCitizenEditor`.
  The ucsim session (WP-N1b): `Source/ThirdParty/UcSimLib` (ucsim.dll, built and staged by `game/scripts/build_ucsim.ps1`;
  replacing it needs an editor restart), `UnrealCitizen/…/Sim/` (one session per game instance, the tick hooks, `/sim` routes).
- `docs/` — analysis, plan, UE design, persistent universe (`04`), game direction (`05-game-direction.md`, D23),
  game mechanics (`game/`),
  `work-packages/` briefs.
- `scripts/` — the nightly run (`nightly.ps1`), the gates (`test.ps1`, `ue_tests.ps1`, `check_determinism.ps1`, `contact_gate.ps1`), the builds
  (`build_ffi`, `build_linux`, `install_dlss`), `lib/affected.ps1` (the change selection the test scripts share),
  `starbreaker.sh` (build + run vendored CLI), `glbinfo.py` and the `verify_*` / `check_*` helpers.
- `out/` — exports (gitignored). Scratch belongs in the session scratchpad.

## Game data

- Star Citizen LIVE `4.10.2`: the installed game's `Data.p4k` (about 162 GB; on the development machine the launcher's
  default place, `LIVE\Data.p4k` under `Roberts Space Industries\StarCitizen` in Program Files). StarBreaker
  auto-discovers it, and nothing in the repository names its path: `cargo run -q --locked -p scbridge-ffi --example
  discover` prints the one found (the `-Full` test gate requires it). **Do not set `SC_DATA_P4K`.**
- Game-derived files (`.glb`, `.dds`, `.png` exports, `.p4k`) never enter git.
- Hard-coding a game value or branching on an asset name is a bug: derive from
  DataCore / P4k, fix the category (see upstream AGENTS.md "Coding Practices").

## Orrery code (D20)

- Orrery (`github.com/baadc0de/orrery`, MIT, the owner's) is **copied as directories into `crates/`**, never added as a
  submodule. Copy only what the current work package needs, when it needs it, after checking that it is relevant.
- Each copied file keeps the MIT notice and a header naming its origin: `orrery afc8eef <original path>` (or the newer
  commit copied from).
- **No Orrery limit or assumption is carried over quietly** (speeds, lattice units, cell size, tick and send rates, lease
  times, uplink budgets, topology thresholds, sizing constants). Each is reviewed against UnrealCitizen assets, Star
  Citizen data and the owner, and recorded in the register in `docs/04-persistent-universe.md` §4. A work package that
  copies Orrery code lists every constant it brings in.
- Canonical game rules never depend on Unreal (no Chaos, CMC or UObjects) and never read Unreal world coordinates.

## Building

- One target directory per checkout: `./target` of the checkout a script runs in (the main one, each worktree), for
  our crates and the vendored CLI, unless `CARGO_TARGET_DIR` is already set, which every script honours
  (`scripts/lib/target.ps1`: `test.ps1`, `cost.ps1`, `build_ffi.ps1`, `build_ucsim.ps1`, `check_determinism.ps1`,
  `contact_gate.ps1`, `ue_tests.ps1`). A script sets it, and any other variable it supplies, for its own cargo calls
  and puts the caller's value back afterwards (`Enter-ScriptEnvironment` / `Exit-ScriptEnvironment`, in `finally`): a
  script run in-process leaves nothing behind for a run in another checkout to take as the caller's choice. Sharing one directory between checkouts saves only the registry dependencies
  (a workspace crate's fingerprint carries its path) and leaves a set of stale variants per checkout. The one
  exception: the editor's prep tests open `<root>/target/debug/scviewer.exe`, so `ue_tests.ps1` builds the writer there.
  **At most two cargo builds at once across all agents** (the owner, 2026-12-28), each in a checkout of its own, the second
  only with memory to spare (an editor with a ship loaded takes up to 17 GB of the machine's 47). UE builds have a
  lock of their own (one UBT/editor build at a time); cargo and UE builds may overlap. **No build, editor or export of
  anybody else runs while the nightly run or a cost measurement (`scripts/cost.ps1`) is going.** Times measured beside
  another build count for nothing, and a test that fails on time alone is run again by itself.
- Use `cargo build` (debug; opt-level 1 like upstream). Release only for shipping and `scripts/cost.ps1`.
- Windows tools the scripts and tests call, on the user PATH: `uv` and Python 3 (`python`, `python3`; `uv run python`
  for project Python), `rg` (ripgrep; the scbridge-ffi C-runner test's shell script) in `%USERPROFILE%\.local\bin`;
  `cargo-nextest` in `%USERPROFILE%\.cargo\bin`; Git Bash for `.sh` scripts. Install anything a
  sandboxed or packaged process sets up outside `AppData` (the Claude desktop app redirects writes there; uv's Python
  lives in `%USERPROFILE%\.local\share\uv\python`, `UV_PYTHON_INSTALL_DIR`). `rsync` and Linux builds are WSL's.
  A shell's `PATH` is not trusted for them: `%LOCALAPPDATA%\Microsoft\WindowsApps` holds a Store stub for `python3` and
  the WSL launcher for `bash`, Git puts only `Git\cmd` on the machine `PATH`, and a process older than a `PATH` change
  does not see `.local\bin`. `scripts/test.ps1` therefore resolves `python3`, `rg` and Git's `bash.exe` itself
  (`scripts/lib/tools.ps1`: the process `PATH`, the registry `PATH`, `.local\bin`; never `WindowsApps` or `System32`)
  and hands them to the C-runner test (`SCBRIDGE_CTEST_PYTHON`, `SCBRIDGE_CTEST_BASH`, `SCBRIDGE_CTEST_PATH`); `-Full`
  refuses to start without them. The gate gives the same answer from PowerShell, Git Bash and the desktop app.
- Keep `target/` bounded with **`scripts/prune_target.ps1`** (a dry run; `-Apply` removes) when it passes ~12 GB.
  cargo 1.100 keeps each unit under `target/<profile>/build/<package>/<hash>/`, one `<hash>` per variant (another
  checkout's path, feature set, flags or lock file): `cargo sweep --maxsize` does not know that layout and cleans
  nothing. The script removes, for workspace packages only, variant directories that are not the newest of their
  unit and were not written in the last 24 hours (`-Hours`); a unit's newest variant stays however old it is. It
  only reports rustc's incremental caches (incremental compilation is off in the dev profile; they reached 15 GB):
  delete `target/<profile>/incremental` by hand, with no build running.
  It removes only what is recognisably cargo's: in a recognised profile (a directory under the target, or under a
  target-triple directory, with cargo's `.cargo-lock` beside `build`), a directory named by a 16-digit unit hash
  whose `fingerprint` holds only unit fingerprints; anything else there is reported and left alone. It holds the
  profile's cargo locks while it works and skips a profile a build holds; it never goes through a junction or
  symbolic link, and refuses a target that is itself one (an older worktree's `target` linked to the main
  checkout's: name the real directory). Removing a variant can only cost a rebuild. Never a blind `cargo clean`.
- Disk: `scripts/worktree_report.ps1` (report only; `-Markdown`) lists every worktree's branch, whether it is merged
  (`yes`: its head is on `origin/main`; `squash`: GitHub has a merged pull request with exactly this head, its merge
  on `origin/main`; `+dirty`: uncommitted files, which no merge covers),
  and the size of its `target`, `cache`, `out`, `game/Content/SC`, Unreal `Intermediate` and `Saved/StagedBuilds`. Each
  worktree builds its own archive cache (up to its cap) and prepared content, and nothing retires a merged worktree:
  the owner decides what goes. Regenerable, largest first: a merged worktree as a whole, stale `out/` directories,
  `game/Intermediate` and `viewer/Intermediate` with `Saved/StagedBuilds` (the next packaging recompiles the game
  target), `target/` (one workspace rebuild), the UE project's `Saved/Import/*.tar` test tars.
- Unreal: **the SCViewer fork of Unreal Engine 6 (Epic's unreleased `ue6-main`), built from source, is the only
  engine** (plan D24; `docs/work-packages/WP-U6-ue6-port.md`): checkout `C:\Users\bojan\UnrealEngine-6-src`, branch
  `scviewer/6.x`, registered as `UE_6_src` (the `.uproject`'s `EngineAssociation`). `scripts/engine_pin.json` names the
  engine commit this repository is built and tested against. **Upstream moves every day and is taken in only by the
  steps of WP-U6 section 6**: a merge (never a rebase, never GitHub's "Sync fork") into the candidate `scviewer/6.x-next`,
  the builds, the gates, a pull request here with the new pin, and with its merge the branch. That is an agent's task, with a brief there, not a script's.
  An engine commit of ours takes the same way, and the new pin is committed here in the pull request
  that needed it. The branch is pushed to the owner's private GitHub fork `baadc0de/UnrealEngine` (remote `fork`;
  `scviewer/5.9` and `5.9-base` there keep the 5.9 fork) only on the owner's word. **No agent publishes an
  engine branch or makes a fork public**: the engine's licence allows it under conditions that are the owner's to meet
  (WP-U6 section 1). Rendering rules that need engine changes are engine features on that branch (WP-E1), with UE's
  behaviour as the default. Scripts take `-Engine` / `$env:UE_ENGINE_ROOT` and default to `%USERPROFILE%\UnrealEngine-6-src`.
  The launcher (binary) engine, the Web / Wasm build, the NVIDIA RTX-fork (UE 5.8) build and the shader text patches of
  D14 (`ue/EnginePatches`, `engine_patches.py`) are gone: WP-E1 carries them as engine features (the SSDO is E1-7,
  `r.SSDO*` and the `SSDO*` post-process settings; `sc.Look.SSDO`). The Lumen World Cache is
  off for now (D13). The deliverable is a standalone game-mode app (plan D2/D3): user-facing code goes in the Runtime
  module; editor-only dependencies stay behind `WITH_EDITOR` with a runtime path kept working.
  A feature that changes the picture or the sound may not exist only behind `WITH_EDITOR`: either prep persists its
  result or the feature is off in every build. Runtime-only state rebuilt when a prepared level loads is listed, with
  its measured cost, in `docs/work-packages/WP-C1-cooked-hangars.md`; the list is empty by default.
- Win64, D3D12 SM6 (`viewer/Config/Windows/WindowsEngine.ini`): build with
  `C:\Users\bojan\UnrealEngine-6-src\Engine\Build\BatchFiles\Build.bat SCViewerEditor Win64 Development -Project=<abs uproject> -WaitMutex`;
  FFI via `scripts/build_ffi.ps1` (the viewer and the editor targets link it, through `SCBridgeImport`; the packaged game does not); NVIDIA DLSS / DLAA via `scripts/install_dlss.ps1` (gitignored
  download, compiled against the fork) — see `viewer/README.md`. Standalone showcase: `game/scripts/package_showcase.ps1
  -Scenario <name> -Config Shipping` (one scenario prepared by the prep step, `UnrealEditor-Cmd <abs>\game\UnrealCitizen.uproject
  -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended`, which fails without
  `-AllowCommandletRendering`; `-SCMaxQuality`; the script's default is Development). Agents may run the prep step at their
  discretion (owner, 2026-11-29); packaging happens only on the owner's request.
- Linux (persistent-universe servers, bots, determinism checks; D20): WSL2 distribution **`archlinux`** on the
  development machine, Rust 1.100.0 via rustup (`wsl -d archlinux`). Build Linux targets in the distribution's own
  filesystem with their own `CARGO_TARGET_DIR`, not in `./target`. Canonical (deterministic) crates build only for
  `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu` with the pinned toolchain and no `-C target-cpu=native`.
  Run `scripts/build_linux.ps1` for the replay workspace in root's `~/uc` (the crates `scripts/build_linux.sh` lists; artifacts in `~/uc-target`).
  The Arch image needs rustup, base-devel, clang and rsync. `scripts/check_determinism.ps1` runs both platforms.

## Process: boards, reviews, the nightly run

The owner's rules since 2026-12-25, for every task, those under way included. Where another document asks for more checks, this section counts.

- **Boards.** Work is coordinated on three GitHub projects: [#2, the Model Viewer](https://github.com/users/baadc0de/projects/2),
  [#3, the Persistent Universe](https://github.com/users/baadc0de/projects/3) (the game), and
  [#4, Engine and Tooling](https://github.com/users/baadc0de/projects/4) (the engine fork, StarBreaker and the import pipeline, build and test
  scripts, the process; its field "Area" says which). A task is a card before anybody works on it: what is to
  be done, the brief or the lines it comes from, what done means, the check that shows it. The card names the agent that has it (Claude, Codex,
  Antigravity, OpenCode or Kimi), one at a time, and what it waits for, the owner among others, and links its pull request, which whoever opens
  it puts on the same board (nothing does that by itself). The session that hands a task out moves its card, because a worker
  in a sandbox may have no network; a worker that finds more work reports it, and it becomes a card, not a part of the task.
- **A task that belongs on none of them** is told to the owner, who makes a project for it.
- **Iterations.** The boards' views "Current iteration" and "Next iteration" show the items, cards and pull requests, by their field Iteration (two weeks each). Whoever
  puts an item on a board or changes its status sets the field with it: the current iteration when it is in progress, in review or done now; when it is Ready, the running
  or coming iteration that it already has, or else the next one (the current one for what is to be done next, a failed gate for example); none in the backlog. The first
  session that starts in a new iteration moves into it what is in progress, in review or Ready and still has an older one: this field only, for all cards of the three
  boards. The cards that report or collect ("Nightly gates", "Triage: …") have none.
- **Findings.** P1 (loses work, wrong results for everybody, a crash) and P2 (a realistic wrong result) are fixed in the task. **P3 findings are
  not fixed unasked**: they are collected on the task's triage card, "Triage: P3 findings of <the task>", on the task's board, each with its place, its effect and what
  a fix would cost, and the owner decides what is fixed and what is dropped. That holds for an agent's own findings as for a reviewer's.
- **A card has one writer**, the session that has its task (and the owner: read it just before you write). An edit replaces the whole text, and with it what somebody
  else has added since it was read.
- **Checks between iterations** are the smallest that can fail for the change, a matter of minutes: the changed target compiles, one Rust test
  binary (`scripts/test.ps1 -Package <crate> -Test <file>`), the editor tests of what changed (`scripts/ue_tests.ps1 -Filter <tests>`, or `-Fast`),
  a changed script's own test, `python scripts/check_docs.py` for documents (do the files, folders and script switches they name exist; a second). **Not between iterations or review rounds**, unless it is what the task is about: `-Full` of
  either script, prep, a scenario or package loaded for a look, GPU tests, the determinism, cost and contact gates, an engine build.
- **A pull request merges** on a review of the whole of it that ends in `VERDICT: merge` (no P1 or P2 open; P3s do not hold it up), with those narrow
  checks on its head. It does not wait for the nightly run, whatever it changes. Its description says what ran, on which commit, and what is left
  to that run.
- **Reviews that do not converge.** When a third round still finds a new P1 or P2 in one part, the owner is told, and that part leaves the pull request to come
  back smaller; it is not reviewed on and on. A tool that one person runs on one machine refuses an unusual state in one line; it does not handle it.
- **The nightly run: `scripts/nightly.ps1`.** All gates described below run once per night, on what is on `main`, each once (the table at the top of the script), in a clone
  that is the run's alone: `<checkout>-nightly`, made with the task of the Windows Task Scheduler by `-Register`, called once in an ordinary checkout. The machine is not woken for it, and a missed
  night is not made up for, because when the machine is on is the owner's choice. While it runs, nobody touches the engine checkout: its commit has to be the pin's
  from the first gate to the last. The result is `out/nightly/<time>/report.md` in that clone, with a log for each gate, and the card "Nightly gates" on board #4.
  **A session that starts looks at that card.** A gate that failed gets a card of its own before anybody works on it, and is the next task when it is a P1 or P2.
  - `scripts/nightly.ps1 -Here -Only <gates>` runs gates of the table in this checkout as it stands (it runs nothing that they need: name the build too), for a task that is about one, or to see a failure again.
  - A gate that is added or changed below is added or changed in that table too, in the same pull request.

## Testing: the fast loop

What runs when is said above: the narrowest check while working and between reviews, the gates once per night. (Measured 2026-12-03 on WP-F8 PR 2: an
agent spent about an hour of a six-hour round waiting on re-prepping all four scenarios and 20 minutes on full editor test runs; on #120, 2026-12-25,
each of ten review rounds cost another one to one and a half hours of gates.) "The gate" below is what the nightly run does.

- **Rust: [cargo-nextest](https://nexte.st)** (`cargo-nextest.exe` in `~/.cargo/bin`, the prebuilt binary from
  `https://get.nexte.st/latest/windows`; config `.config/nextest.toml`). Each test runs in its own process, all binaries
  in parallel. The rules crates' long tests are four: the narrow-phase oracle's random casts and carriage sweeps
  (107 s and 25 s checked one after the other; 5 s and 1 s on 32 threads since they check their casts on scoped
  threads) and two single-threaded ones of about 25 s (the clamped-cooldown restore, the replay boundaries); the
  `quick` profile leaves those four out and runs the rules crates' other tests in about 5 s. The `ci` profile (no fail-fast, a JUnit report in
  `target/nextest/ci/junit.xml`) is for a PR's verification section and runs only when selected,
  `cargo nextest run --profile ci`: `scripts/test.ps1` selects `quick`, and `default` with `-Full`, neither of
  which writes the report.
  - **The inner loop is one test binary: `scripts/test.ps1 -Package uc-rules -Test walk_exit`** (`-Test a,b` for
    several, `-Lib` for the crate's unit tests; nextest's `--test` / `--lib`). A filterset (`-Expr`, `-E`) only chooses
    what runs: cargo still builds every test binary of every selected package (uc-rules has 30, 12–24 s each), so
    `-E 'binary(=walk_exit)'` alone pays for all of them. `-Test` builds the library and that one binary (measured
    after touching `crates/uc-rules/src/lib.rs`, on a busy machine: 65 s without, 33 s with). `-Package <crate> -Expr
    'binary(=<name>)'`, exactly that form, is narrowed the same way by the script, by the kind of the crate's cargo
    target of that name (`--test`, `--lib`, or `--bin <name>` for an executable's unit tests); a direct
    `cargo nextest run` is not.
  - While iterating more widely: `scripts/test.ps1` runs the **quick** profile (fail-fast; without the rules crates'
    four long tests and without the archive readers) for the crates a change
    since `origin/main` can affect: the crates it belongs to, the crates whose string literals name it or its
    directory (fixtures, corpus files, `game/Config`, other crates' test data), and every workspace crate depending on
    those; a root manifest, `Cargo.lock`, `.cargo`, the nextest config or the StarBreaker submodule selects every
    crate. `-Why` prints the reasons; `-Base HEAD` takes uncommitted changes only; `-Expr '<filterset>'` narrows within
    that scope (`binary(/^walk/)`, `test(/seat_exit/)`); `-Filter <name>` matches test names.
    `quick` never opens `Data.p4k`: a rules-crate change selects the viewer crates as dependents, and their `live_*`
    readers (one at a time, minutes) are the gate's. A viewer-crate change therefore does not run its archive readers
    under `quick` either: run them by name with `-Profile default`, or leave them to `-Full`.
  - **The gate is `scripts/test.ps1 -Full`**, once per night: every workspace test, `--locked`, the `default` profile.
    The archive readers run one at a time (group `heavy`); the rules crates' two single-threaded long tests run
    beside them and beside each other (group `rules-cpu`); the two narrow-phase oracle tests check their casts on all
    cores (same seeds, same cases, the failing cast index named) and so each runs alone, taking every test slot for
    its few seconds (beside other tests it would starve ucsim's live-timing tests of the cores it uses). `-Full` first resolves `python3`, `rg` and Git's `bash`
    for the C-runner test and requires the installed archive. Selection is for iterating and never replaces it.
  - Real-pack and P4k tests stay `#[ignore]`d and run with the `archive` profile, one at a time, never cut off before
    two hours: `scripts/test.ps1 -Profile archive -Package <crate> -Test <test file> -Pass '--run-ignored only'`
    (`-Filter` matches test names, not binaries).
  - Build only what you run: `-Test` / `-Lib` build single binaries, `-p <crate>` (or the script's selection) those
    crates' test binaries; `--workspace` builds the viewer's (StarBreaker) as well.
- **Unreal automation: `scripts/ue_tests.ps1`**, `-nullrhi`, one editor process per project.
  - **The gate is `-Full`**, once per night: it
    rebuilds `ucsim.dll` and `scbridge.dll`, each with its C header checked against the Rust ABI and the staged copy
    (`-NoHeaderWrite`: drift fails, never repaired there), the writer (into `./target`) and the editor target, and
    runs every automation test of the game project (the count moves with every merge: `-Full -DryRun` prints it; the
    editor took 3 to 6 minutes, warm to cold derived data, 182–368 s for the 346 tests of 2026-12-04) and of the viewer project
    (195 tests on 2026-12-25, a minute). The rebuild
    steps before the editor starts cost about a minute with nothing to rebuild: each step's seconds and
    `rebuild_seconds=` are printed (the summary line's `seconds=` is the editor alone). A fresh worktree pays for a
    whole editor-target build and a cold archive cache on its first run.
  - While iterating, the default selects the modules a change reaches (its own module, the external module of a Rust
    crate the editor loads, the staged corpus, their dependents; anything outside a module runs everything), and
    `-Fast` the test files a changed file reaches through includes. Both can miss a test: they never replace `-Full`.
    They rebuild only what the change can make stale (`-NoRebuild` when you just built).
  - A run fails on any result but Success, on a selected test that did not run, and on an editor still running after
    `-TimeoutMin` (90; killed). Prerequisite exits (`<TAG> skipped`, `Supply -<switch>`) are judged against the
    checked-in table `scripts/lib/prerequisite_exits.psd1`: such a test passed without checking, so the verdict is
    never a plain `PASS` beside one (`PASS (<n> prerequisite exits: <tests>; ...)`), and each is printed with its
    dedicated gate command (`scripts/contact_gate.ps1`, ...). **An exit the table does not
    know fails the run**: a test that gains an early exit adds it to the table, with its gate, in the same PR (an
    ordinary log line that says "skipped" is entered as `Kind = 'log'`). Tests no run can reach (`NonNullRHI` under
    `-nullrhi`, a module the run projects do not load) are listed as outstanding gates. `-Filter 'A+B'` names tests
    or groups (each must name a test) and runs exactly those: a test goes to the engine as `^name$`, a group as the
    prefix `^name.` (a bare name is a substring there); `-DryRun -Why` shows the selection, the reasons and the rebuilds.
    `game/scripts/sim-tests.ps1` (two fresh-editor runs) is for session-lifetime checks.
  - **A dedicated gate passes `-RequireWitness`** (`& scripts/ue_tests.ps1 -Filter <test> -RequireWitness -ExtraArgs
    @('-SCPackage=<export root>')`; also on `sim-tests.ps1`): the named test passes again when its prerequisite is
    still missing (a wrong path, a scenario that is not prepared), and the switch makes that early exit, a selected
    test that cannot run here, or a requested group without a result in this run, a failure; `-RequireLine <regex>`
    with it also requires the line a witness prints when it ran (for a case a test passes by without a message).
    The table's `Run` commands are written that way and are PowerShell command
    lines for the repository root as they stand. The recognition of an early exit is a convention (the forms above
    and the untagged lines `scripts/lib/editor.ps1` lists): a test that returns early says `<TAG> ... skipped`.
  - The scripts of this repository that run the editor to completion go through `Invoke-Editor`
    (`scripts/lib/editor.ps1`: `ue_tests.ps1`, `sim-tests.ps1` and with it `contact_gate.ps1` and
    `record_only_startup.ps1`, `f10_record_checks.ps1`, `f10_terrain_checks.ps1`, every editor run of
    `package_showcase.ps1`): it waits for the editor alone (`Start-Process -Wait` also waits for the zenserver the
    editor leaves running, and never returns on a machine where this editor started it), reads only the log of this
    launch, and kills an editor that outlives its time limit (`$env:UE_EDITOR_TIMEOUT_MIN` overrides every script's
    limit). A new script uses it; none calls `Start-Process -Wait` on the editor.
  - Two tests change files for a check and restore them from memory before they end: `UnrealCitizen.Prepare.DeepRefusals`
    (a prepared vehicle pack, a prepared map, asset or loose `audio.json`, the scenario or world-route definition under
    `game/Config`) and `LevelManifest`. An editor killed at its time limit while one of them runs can leave a change
    behind; `Invoke-Editor` says so when it kills one. Repair: read `git diff -- game/Config` and revert only that
    test's change to the scenario or route file (not the folder: other edits there are yours), then prepare the
    scenario again with `-Force` (an ordinary prep keeps a level whose stamp is current) and check its content. (Kill-safe
    backups were tried and withdrawn in review; a follow-up.)
- **Prep** (`-run=SCPrepare`) re-runs the pack writer for every pack of a scenario: re-prep **only the scenarios whose
  packs or record a change can alter**, after the last change that can alter them (a later fix that changes a pack or
  a record means prepping again; the final checks must see the head's artifacts). A warm archive cache makes a pack
  seconds (the large hangar 5–9 s, `c2_hangar` 36 s warm against 262 s cold); a miss costs one to five minutes per
  source (hangars 1–1.5 min, the C2 3 min, the rest stop 3–5 min), and each source is exported twice, once with the editor's
  options and once with the writer's (no materials, no lights; sharing one package is held back, see
  `sim_pack::export_model`). Packages are 0.9–4.5 GB for ships and hangars and 13.3 GB for the rest stop;
  `phase1_route` needs about 45 GB of cache for both variants. **Memory** (private commit, measured 2026-12-27):
  an export of the rest stop takes 26 GB, of a hangar 8 GB; the editor 43 GB while it imports the rest stop and about 7 GB
  between two levels, which it unloads after each save (`SC_PREPARE unloaded … editor_commit_mb=<after> (<before> …)
  peak_editor_commit_mb=…`). A prep with the rest stop therefore wants 45 GB beside what else runs: no other editor and no
  heavy build with it. An editor that is much larger after an unload holds something it should not.
  - **Layout.** The archive cache is `cache/v2/` of the repository root (`CACHE_LAYOUT_DIR`): its `manifest.json`,
    the packages and indexes with their sidecars, and `pins/`. A checkout of `main` before the WP-H pipeline pass
    keeps its own files at the top of `cache/` and never looks into `v2/`, so the two can share a `cache/` without
    serving or evicting each other's entries. Nothing is migrated: the first prep on `v2` is cold. The top-level
    `*.tar`, `*.bin` and `manifest.json` of the old layout can be deleted by hand once no older checkout uses that
    cache (the UE-side `cache/processed/` is another cache and stays).
  - **Outcome lines.** Each child's `SC_PREPARE_CHILD` line ends with
    `cache=hit(…)|miss(hits=<h>,misses=<m>,evicted_mb=<e>) why="<reason per miss>"`, the editor's own exports print
    `SC_PREPARE exported … cache=hit|miss evicted_mb=<e> why="…"`, and the run starts with `SC_PREPARE cache dir=…
    cap_gb=… need_gb=… override_gb=… pin_since=…`. A miss says why: `absent`, `evicted (<MB>, <s> ago, under a cap of
    <n> GiB)`, `key differs: <the parts of the key that differ, cached and wanted>`, `removed` (the file deleted behind
    the cache's back) or `corrupt: …`. A warm prep is all hits with `evicted_mb=0`; anything else that costs later
    (an eviction, pinned entries over the cap, a cap below prep's need) is an `SC_PREPARE_WARN` line.
  - **Key.** `CACHE_FORMAT_VERSION`, the exporter identity, the archive build, the entity and the export options. The
    identity (`EXPORTER_VERSION`, `crates/scviewer-core/build.rs`) is the vendored exporter's revision; when its tree
    is dirty, a hash of its changes (the diff and the untracked files), so every further edit is a new key; and a hash
    of the scviewer-core sources that shape cached bytes (`exporter_identity.rs`'s `CACHED_BYTES_SOURCES`: the package
    export, the tar, thrusters and the DataCore records they read, engine textures and the render fixture they embed
    (`StarEngineRender.json`), options, player, catalogue, index; a test holds the list closed over the helpers and the
    `include_str!`/`include_bytes!` files they use). A dirty tree is hashed byte for byte, and a build whose git cannot
    list the dirty changes fails rather than name them `dirty=true`. An edit to one of those makes the
    next prep cold; rebuilding the rest of the writer keeps the cache (measured). `CACHE_FORMAT_VERSION` is bumped for
    what that list cannot see: a consumer-visible format change, or a change in a helper outside it.
  - **Cap.** A write evicts least recently used entries down to the cap: the user's `SCVIEWER_CACHE_CAP_GB` when set
    (it overrides everything), else what prep states it needs (`[UnrealCitizen.Prepare] CacheCapGb` in
    `game/Config/DefaultGame.ini`, 48: the largest scenario's packages), else the need the last prep recorded in the
    cache's `manifest.json` (so a test or the viewer run later does not trim the cache to its own default), else
    20 GiB. Prep pins what its run uses (its editor session and its children), and the pin is on record in the cache,
    one file per process outside the manifest (`cache/v2/pins/<pid>-<start>.json`: process id, process start time,
    since when): no writer and no explicit eviction (`sc_cache_evict`, even to zero), in whichever process, removes an
    entry a live run has used, whatever the cap. A pin goes only when its process has exited or its id names another
    process; one whose process cannot be queried is kept, and an unreadable pin record holds everything while its
    process may run. A lost or broken `manifest.json` loses no pin, and while a pin holds the entries recovered from
    disk count as just used. Uses are stamped by the cache's own clock, which never runs backwards, so setting the
    system clock back makes nothing evictable. Entries pinned beyond the cap are kept
    and reported (`over_cap_mb`). The browser index is named by format, build and exporter identity
    (`entities.v<N>.<build>.<identity>.bin`): two checkouts of different identities sharing a cache keep one each.
  - **Copying a cache.** Every published file has a sidecar beside it (`<name>.meta`: its key, size and SHA-256,
    written once the file is complete). Copy a package **with its sidecar** into another checkout's `cache/v2/` and it
    is adopted at its first lookup (reported as `adopted …`) or listed at the next write, with or without a
    `manifest.json`. A file without a sidecar that vouches for it (none, another key's, other bytes: a copy still in
    progress, a renamed file, a publication interrupted before its sidecar) is refused, reported (`unverified: …`)
    and deleted at the next lookup, write, eviction or manifest rebuild.
  Run prep from the checkout it prepares (the cache is `./cache/v2` of the repository root; the writer's children are
  given the editor's cache directory, and `--no-cache` when the editor has none, `-SCCacheDir=none`).
- **Wide gates, in the nightly run**, with every switch and scenario named here, whatever has changed. What a gate
  covers is said with it, for the reader of a failure, and for the task that is about it. The commands are the ones #107 and #111 ran. The record-taking
  ones (the determinism switches below and the contact runs) read prepared records
  (`game/Content/SCPrepared/<scenario>.json`, written by prep, not in git), so those scenarios are prepared on the
  head first, and so is `c2_hangar` for the walker cost gate, which reads that scenario's prepared packs
  (`game/Content/SCPacks/c2_hangar`) and only prints `skipped` without them. Only the bare determinism run (the
  corpus) needs no prep.
  - **The rules** (the crates of the replay workspace, `scripts/build_linux.sh`'s list, and the corpus):
    `scripts/check_determinism.ps1`, the corpus on Windows and Arch (Arch also runs the replay workspace's unit
    tests there). Its switches add the real-content witnesses:
    - `-QuantumRoute game/Content/SCPrepared/phase1_route.json` for the quantum leg or the world it crosses (WP-F6 §12);
    - `-WalkC2 game/Content/SCPrepared/c2_hangar.json` for the motor, its queries, doors, lifts or the broad phase
      (WP-F8 §9.3): the 10-minute walk starts from the exit feet in the record's `player_start`, which `c2_hangar`
      records (`exit_witness`);
    - `-Landing game/Content/SCPrepared/phase1_route.json,game/Content/SCPrepared/phase1_clearance.json` for
      `landing/` or content admission (WP-F7 §16 PR 1).
  - **The motor and its queries:** the cost measurement, 25 µs p99 per walker-tick (WP-F8 §10 "Cost"):
    **`scripts/cost.ps1`**, every cost test of the deterministic crates (a test named `*cost*`, or any test of a
    `tests/cost*.rs`) in one release build, one at a time, and one table of their `…COST` lines (`-Out <file>` to
    compare two runs; on an idle machine). The walker test reads this checkout's prepared `c2_hangar` packs
    (`UC_C2_HANGAR_PACKS`) and asserts nothing about the target: the run counts only if the table has its
    measure (p99 ≤ 25), not `(skipped)`; the nightly run checks that row. It has no Arch run yet.
  - **Placement and contact:** `scripts/contact_gate.ps1` (default `-Scenario c2_hangar`), and the clearance
    runs `-Scenario phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2` (and `1`) and `-Vehicle DRAK_Golem
    -Environment 0` (WP-F8 §8). These three refuse for now: the game does not yet put ships at rest on their pads
    (WP-F8 note i30, open for WP-F7), and the nightly run passes on exactly that refusal. In Arch it only builds and runs the bot. `-RulesOnly` leaves out the Unreal
    half and is not the gate.

## Working rules

- Every WP = one branch `wp/<id>-<slug>` → PR → squash into `main`. Cross-review by
  another model than the author's before merge: Codex Terra, Antigravity (`agy`) or Claude. Codex Astra reviews only what has pictures or a graphic style to
  judge (the owner, 2026-12-26).
- Rust files start with a `//!` module header. Tests first for bug fixes.
- Verification commands and their output go in the PR description.
- Docs change in the same PR as the contract they describe.
- A change to the rules digest's inputs (the `.rs` files under `src` of `uc-pack`, `uc-protocol`, `uc-core` and
  `uc-rules`, and their manifests; `uc-rules/build.rs`) that keeps results still changes the digest and so invalidates
  stored checkpoints: allowed without a version bump in Phase 1; its PR states "digest changes, version and corpus unchanged"
  (`docs/04-persistent-universe.md` §3).
- Commits in this repo end with the attribution trailer the harness prescribes;
  commits inside `vendor/StarBreaker` carry none.
- Use `uv run python` for project Python; `python3 -I` when reading untrusted/exported data.
