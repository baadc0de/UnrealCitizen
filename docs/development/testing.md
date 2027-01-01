# Testing: the tools and the gates in detail

For looking up. What runs when is said in `AGENTS.md`, "Process"; the short form of the commands is there under "Testing: the fast loop".

(Measured 2026-12-03 on WP-F8 PR 2: an
agent spent about an hour of a six-hour round waiting on re-prepping all four scenarios and 20 minutes on full editor test runs; on #120, 2026-12-25,
each of ten review rounds cost another one to one and a half hours of gates; on 2026-12-28 three tests that export took 147 of the 169 seconds of 209 editor
tests.) "The gate" below is what the nightly run does.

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
    runs the editor automation of the game project (the count moves with every merge: `-Full -DryRun` prints it; the
    editor took 3 to 6 minutes, warm to cold derived data, 182–368 s for the 346 tests of 2026-12-04) and of the viewer project
    (195 tests on 2026-12-25, a minute). The rebuild
    steps before the editor starts cost about a minute with nothing to rebuild: each step's seconds and
    `rebuild_seconds=` are printed (the summary line's `seconds=` is the editor alone). A fresh worktree pays for a
    whole editor-target build and a cold archive cache on its first run.
  - While iterating, the default selects the modules a change reaches (its own module, the external module of a Rust
    crate the editor loads, the staged corpus, their dependents; anything outside a module runs everything), and
    `-Fast` the test files a changed file reaches through includes. Both can miss a test, and both leave the slow ones (`$nightlyTests` in the script) to
    the nightly run, unless the change is in the test's own file: they never replace `-Full`.
    They rebuild only what the change can make stale (`-NoRebuild` when you just built).
  - A run fails on any result but Success, on a selected test that did not run, and on an editor still running after
    `-TimeoutMin` (90; killed). Prerequisite exits (`<TAG> skipped`, `Supply -<switch>`) are judged against the
    checked-in table `scripts/lib/prerequisite_exits.psd1`: such a test passed without checking, so the verdict is
    never a plain `PASS` beside one (`PASS (<n> prerequisite exits: <tests>; ...)`), and each is printed with its
    dedicated gate command (`scripts/contact_gate.ps1`, ...). **An exit the table does not
    know fails the run**: a test that gains an early exit adds it to the table, with its gate, in the same PR (an
    ordinary log line that says "skipped" is entered as `Kind = 'log'`). Tests no run can reach (`NonNullRHI` under
    `-nullrhi`, a different build target or an unloaded module) are listed as outstanding gates. The runtime-mesh gate cooks the Viewer map and runs the Development game tests with RHI.
    Its forest test needs a local Star Citizen installation and uses a temporary processed cache.
    -Filter 'A+B'` names tests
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
- **The nightly run: `scripts/nightly.ps1`**, whose table names every gate. `-Register`, called once in an ordinary checkout, makes the clone `<checkout>-nightly` and the task of
  the Windows Task Scheduler. The result is `out/nightly/<time>/report.md` in that clone, with a log for each gate and, after a failure, `triage.md`; the engine's commit has to be the
  pin's from the first gate to the last. `scripts/nightly.ps1 -Here -Only <gates>` runs gates of the table in this checkout as it stands, for a task that is about one, or to see a
  failure again (it runs nothing that they need: name the build too).
  After `runtime-mesh`, `viewer-package` builds a Windows Shipping ZIP and `viewer-check` runs the unpacked viewer with an empty private cache.
  The check loads a Cutlass Black in the default hangar, verifies that the archive and mesh-builder DLLs came from the unpacked ZIP, and saves the log and a screenshot.
  The screenshot must be at least 640×360. On a 32×24 sample grid, the 95th-percentile luminance must reach 24 out of 255 and be at least 16 above the 5th percentile.
  Then it opens "Outdoors" in a storm with the same ship: the log has to witness the ground, the clouds, the shelter map and the rain, and its screenshot meets the same limits.
  The scheduled night publishes a date-stamped GitHub prerelease when both engine pin checks, the viewer build, GPU checks, runtime mesh, ZIP checks, Rust tests and `ue-viewer` pass and viewer files have changed since the preceding release.
  The result appears in the report and on the nightly card. `ue-game` reports the game's editor tests independently, and `-Here` runs locally.
- **Wide gates, in the nightly run**, with every switch and scenario named here, whatever has changed. What a gate
  covers is said with it, for the reader of a failure, and for the task that is about it. The commands are the ones #107 and #111 ran. The record-taking
  ones (the determinism switches below and the contact runs) read prepared records
  (`game/Content/SCPrepared/<scenario>.json`, written by prep, not in git), so those scenarios are prepared on the
  head first, and so is `c2_hangar` for the walker cost gate, which reads that scenario's prepared packs
  (`game/Content/SCPacks/c2_hangar`) and only prints `skipped` without them. Only the bare determinism run (the
  corpus) needs no prep.
  - **The rules** (the crates of the replay workspace, `scripts/build_linux.sh`'s list, and the corpus):
    `scripts/check_determinism.ps1`, the corpus on Windows and Arch, the two sides of every mode beside each other
    after the builds, which go one after the other (Arch also runs the replay workspace's unit tests there, in
    its build pass). Its switches add the real-content witnesses:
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
  - **Round ground** runs in the nightly `planet` gate. The gate makes the canonical piece library under
    `out/planet/pieces` if absent, then runs the ignored `uc-planet` test in `tests/pin.rs`. One big body
    supplies the pins and the checks for edges, bounds, chunks, the detail error table and mountain pits.
    For a local cost run, set `UC_PLANET_PIECES` if the canonical library lives elsewhere and select
    `-Filter planet_cost` in `scripts/cost.ps1`.
