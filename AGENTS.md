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
- The repository (GitHub `baadc0de/UnrealCitizen`, formerly `SC_UE_ModelViewer`) is being split into the
  StarBreaker core, the viewer and the UnrealCitizen game: `docs/work-packages/WP-O1-unrealcitizen-split.md`.
- `plugins/SCBridge/` — the shared Unreal plugin: Runtime module (ships and places, doors and panels, player, HUD, RPC
  harness, the viewer shell and its extension points `SCViewerShell.h` / `SCRpcExtension.h`, the archive and importer
  interfaces `SCArchive.h` / `SCImport.h`). No archive library: a packaged game ships it alone. It never depends on game code.
- `plugins/SCBridgeImport/` — importing from the archive: module `SCBridgeImport` (FFI client, package reader, import
  job and importers, processed caches, Ogg decoder, the tests that import), `SCBridgeFx` (effects build, editor),
  `ThirdParty/SCBridgeLib`. The viewer enables it; the game in editor targets only.
- `viewer/` — the viewer Unreal project (`SCViewer.uproject`; game-mode app, Viewer level), its `scripts/`
  (RPC driver in `scripts/rpc/`, `Start-SCViewer -Game` launches UnrealCitizen) and `verification/` records.
- `game/` — the UnrealCitizen Unreal project (`UnrealCitizen.uproject`): module `UnrealCitizen` (cargo, mobiGlas,
  Ship Link, Garage, music, their RPC routes; registers them with the shell), editor module `UnrealCitizenEditor`
  (cooking, Keep as assets), `Config/Cargo`, `scripts/` (cooks, packaging). Build target `UnrealCitizenEditor`.
  The ucsim session (WP-N1b): `Source/ThirdParty/UcSimLib` (ucsim.dll, built and staged by `game/scripts/build_ucsim.ps1`;
  replacing it needs an editor restart), `UnrealCitizen/…/Sim/` (one session per game instance, the tick hooks, `/sim` routes).
- `docs/` — analysis, plan, UE design, persistent universe (`04`), game direction (`05-game-direction.md`, D23),
  game mechanics (`game/`),
  `work-packages/` briefs.
- `scripts/` — the gates (`test.ps1`, `ue_tests.ps1`, `check_determinism.ps1`, `contact_gate.ps1`), the builds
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

- One shared `CARGO_TARGET_DIR=./target` for our crates and the vendored CLI.
  **Cargo builds are sequential across agents** — never two at once. UE builds are a
  second lock (one UBT/editor build at a time); cargo and UE builds may overlap.
- Use `cargo build` (debug; opt-level 1 like upstream). Release only for shipping.
- Windows tools the scripts and tests call, on the user PATH: `uv` and Python 3 (`python`, `python3`; `uv run python`
  for project Python), `rg` (ripgrep; the scbridge-ffi C-runner test's shell script) in `%USERPROFILE%\.local\bin`;
  `cargo-nextest` and `cargo-sweep` in `%USERPROFILE%\.cargo\bin`; Git Bash for `.sh` scripts. Install anything a
  sandboxed or packaged process sets up outside `AppData` (the Claude desktop app redirects writes there; uv's Python
  lives in `%USERPROFILE%\.local\share\uv\python`, `UV_PYTHON_INSTALL_DIR`). `rsync` and Linux builds are WSL's.
- Keep `target/` bounded: incremental compilation is off in the dev profile (its caches
  reached 15 GB); run `cargo sweep --maxsize 10GB .` when `target/` passes ~12 GB and
  delete `target/debug/incremental` if it reappears. Never a blind `cargo clean`.
  The drive is nearly full (`C:` 93 % used, about 134 GB free on 2026-12-04; check before a large build or prep);
  the UE project's `Saved/Import/*.tar` test tars are regenerable scratch.
- Unreal: **the SCViewer fork of UE 5.9, built from source, is the only engine** (plan D17): checkout
  `C:\Users\bojan\UnrealEngine-5.9-src`, branch `scviewer/5.9`, registered as `UE_5.9_src` (the `.uproject`'s
  `EngineAssociation`). The fork is backed up (owner, 2026-12-04): `scviewer/5.9` is pushed to the owner's private
  GitHub fork `baadc0de/UnrealEngine` (remote `fork` in the engine checkout; `5.9-base` there marks the upstream merge
  base `17f82df363`). Push `scviewer/5.9` there after every engine commit; a later 6.x port goes on its own
  `scviewer/6.x` branch. Rendering rules that need engine changes are engine features on that branch (WP-E1), with UE's
  behaviour as the default. Scripts take `-Engine` / `$env:UE_ENGINE_ROOT` and default to `%USERPROFILE%\UnrealEngine-5.9-src`.
  The launcher (binary) engine, the Web / Wasm build, the NVIDIA RTX-fork (UE 5.8) build and the shader text patches of
  D14 (`ue/EnginePatches`, `engine_patches.py`) are gone: WP-E1 carries them as engine features (the SSDO is E1-7,
  `r.SSDO*` and the `SSDO*` post-process settings; `sc.Look.SSDO`). The Lumen World Cache is
  off for now (D13). The deliverable is a standalone game-mode app (plan D2/D3): user-facing code goes in the Runtime
  module; editor-only dependencies stay behind `WITH_EDITOR` with a runtime path kept working.
  A feature that changes the picture or the sound may not exist only behind `WITH_EDITOR`: either prep persists its
  result or the feature is off in every build. Runtime-only state rebuilt when a prepared level loads is listed, with
  its measured cost, in `docs/work-packages/WP-C1-cooked-hangars.md`; the list is empty by default.
- Win64, D3D12 SM6 (`viewer/Config/Windows/WindowsEngine.ini`): build with
  `C:\Users\bojan\UnrealEngine-5.9-src\Engine\Build\BatchFiles\Build.bat SCViewerEditor Win64 Development -Project=<abs uproject> -WaitMutex`;
  FFI via `scripts/build_ffi.ps1` (the viewer and the editor targets link it, through `SCBridgeImport`; the packaged game does not); NVIDIA DLSS / DLAA via `scripts/install_dlss.ps1` (gitignored
  download, compiled against the fork) — see `viewer/README.md`. Standalone showcase: `game/scripts/package_showcase.ps1
  -Scenario <name> -Config Shipping` (one scenario prepared by the prep step, `UnrealEditor-Cmd game/UnrealCitizen.uproject
  -run=SCPrepare -Scenario=<name> -AllowCommandletRendering -unattended`, which fails without
  `-AllowCommandletRendering`; `-SCMaxQuality`; the script's default is Development). Agents may run the prep step at their
  discretion (owner, 2026-11-29); packaging happens only on the owner's request.
- Linux (persistent-universe servers, bots, determinism checks; D20): WSL2 distribution **`archlinux`** on the
  development machine, Rust 1.100.0 via rustup (`wsl -d archlinux`). Build Linux targets in the distribution's own
  filesystem with their own `CARGO_TARGET_DIR`, not in `./target`. Canonical (deterministic) crates build only for
  `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu` with the pinned toolchain and no `-C target-cpu=native`.
  Run `scripts/build_linux.ps1` for the replay workspace in root's `~/uc` (the crates `scripts/build_linux.sh` lists; artifacts in `~/uc-target`).
  The Arch image needs rustup, base-devel, clang and rsync. `scripts/check_determinism.ps1` runs both platforms.

## Testing: the fast loop

Iterate on the narrowest check that can fail; run the wide gates after the **last** change they cover, once per push
or review round, not after every edit (measured 2026-12-03 on WP-F8 PR 2: an agent spent about an hour of a six-hour
round waiting on re-prepping all four scenarios and 20 minutes on full editor test runs). Narrow checks never replace a
gate the PR needs: every gate a PR's verification lists runs on the head that is pushed.

- **Rust: [cargo-nextest](https://nexte.st)** (`cargo-nextest.exe` in `~/.cargo/bin`, the prebuilt binary from
  `https://get.nexte.st/latest/windows`; config `.config/nextest.toml`). Each test runs in its own process, all binaries
  in parallel. Measured 2026-12-03 (#108; the counts move with every merge): the rules crates' 622 tests take 100 s,
  nearly all of it four tests (the narrow-phase oracle's random casts, 99 s); the `quick` profile runs the other 618
  in 5 s. The `ci` profile (no fail-fast, a JUnit report in `target/nextest/ci/junit.xml`) is for a PR's
  verification section and runs only when selected, `cargo nextest run --profile ci`: `scripts/test.ps1` selects
  `quick`, and `default` with `-Full`, neither of which writes the report.
  - While iterating: `scripts/test.ps1` runs the **quick** profile (no heavy tests, fail-fast) for the crates a change
    since `origin/main` can affect: the crates it belongs to, the crates whose string literals name it or its
    directory (fixtures, corpus files, `game/Config`, other crates' test data), and every workspace crate depending on
    those; a root manifest, `Cargo.lock`, `.cargo`, the nextest config or the StarBreaker submodule selects every
    crate. `-Why` prints the reasons; `-Base HEAD` takes uncommitted changes only; `-Expr '<filterset>'` narrows within
    that scope (`binary(/^walk/)`, `test(/seat_exit/)`); `-Filter <name>` matches test names. Or directly:
    `cargo nextest run -p uc-rules --profile quick -E 'binary(=walk_exit)'`.
  - **The gate is `scripts/test.ps1 -Full`**, once per push: every workspace test, the `default` profile, heavy tests
    and the `live_*` archive readers one at a time. Selection is for iterating and never replaces it.
  - Real-pack and P4k tests stay `#[ignore]`d and run with the `archive` profile, one at a time, never cut off before
    two hours: `scripts/test.ps1 -Profile archive -Package <crate> -Expr 'binary(=<test file>)' -Pass '--run-ignored only'`
    (`-Filter` matches test names, not binaries).
  - Build only what you run: `-p <crate>` (or the script) builds those crates' test binaries; `--workspace` builds the
    viewer's (StarBreaker) as well.
- **Unreal automation: `scripts/ue_tests.ps1`**, `-nullrhi`, one editor process per project.
  - **The gate is `-Full`**, once per push after the last C++, editor-loaded Rust, asset or configuration change: it
    checks the staged C headers against the Rust ABI (drift fails, never repaired there), rebuilds `ucsim.dll`,
    `scbridge.dll`, the writer (into `./target`) and the editor target, and runs every automation test of the game
    project (342 tests, about 10 minutes, measured 2026-12-03), plus the viewer project's when anything under `viewer/`
    changed.
  - While iterating, the default selects the modules a change reaches (its own module, the external module of a Rust
    crate the editor loads, the staged corpus, their dependents; anything outside a module runs everything), and
    `-Fast` the test files a changed file reaches through includes. Both can miss a test: they never replace `-Full`.
    They rebuild only what the change can make stale (`-NoRebuild` when you just built).
  - A run fails on any result but Success and on a selected test that did not run. Prerequisite exits (`<TAG> skipped`,
    `Supply -<switch>`, `start the editor with`) are reported: such a test passed without checking, and its dedicated
    gate (`scripts/contact_gate.ps1`, ...) is the PR's to run. Tests no run can reach (`NonNullRHI` under `-nullrhi`, a
    module the run projects do not load) are listed as outstanding gates. `-Filter 'A+B'` names groups (each must name
    a test); `-DryRun -Why` shows the selection, the reasons and the rebuilds. `game/scripts/sim-tests.ps1` (two
    fresh-editor runs) is for session-lifetime checks.
- **Prep** (`-run=SCPrepare`) re-runs the pack writer for every pack of a scenario: re-prep **only the scenarios whose
  packs or record a change can alter**, after the last change that can alter them (a later fix that changes a pack or
  a record means prepping again; the final checks must see the head's artifacts). A warm archive cache makes a pack
  seconds (the large hangar 5–9 s, `c2_hangar` 36 s warm against 262 s cold); a miss costs one to eight minutes per
  environment (hangars 1–2.5 min, the rest stop 5–10 min), and each source is exported twice, once with the editor's
  options and once with the writer's (no materials, no lights; sharing one package is held back, see
  `sim_pack::export_model`). Packages are 0.9–4.5 GB for ships and hangars and 13.3 GB for the rest stop;
  `phase1_route` needs about 45 GB of cache for both variants. An export **commits** far more memory than it touches
  (the rest stop's: over 100 GB of private commit at a working set near 12 GB, measured 2026-12-04), so a cold
  `phase1_route` prep needs the machine's commit to itself: with other editors running it fails at the system's limit.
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
    export, the tar, thrusters, engine textures, options, player, catalogue, index). An edit to one of those makes the
    next prep cold; rebuilding the rest of the writer keeps the cache (measured). `CACHE_FORMAT_VERSION` is bumped for
    what that list cannot see: a consumer-visible format change, or a change in a helper outside it.
  - **Cap.** A write evicts least recently used entries down to the cap: the user's `SCVIEWER_CACHE_CAP_GB` when set
    (it overrides everything), else what prep states it needs (`[UnrealCitizen.Prepare] CacheCapGb` in
    `game/Config/DefaultGame.ini`, 48: the largest scenario's packages), else the need the last prep recorded in the
    cache's `manifest.json` (so a test or the viewer run later does not trim the cache to its own default), else
    20 GiB. Prep pins what its run uses (its editor session and its children), and the pin is on record in the cache
    (`manifest.json`: process id, process start time, since when): no writer, in whichever process, evicts an entry a
    live run has used, whatever the cap; a pin goes with its process. Entries pinned beyond the cap are kept and
    reported (`over_cap_mb`).
  - **Copying a cache.** Every published file has a sidecar beside it (`<name>.meta`: its key, size and SHA-256,
    written once the file is complete). Copy a package **with its sidecar** into another checkout's `cache/` and it is
    adopted at its first lookup (reported as `adopted …`), with or without a `manifest.json`. A file without a sidecar
    that vouches for it (none, another key's, other bytes: a copy still in progress, a renamed file) is refused and
    reported (`unverified: …`), and the export that follows replaces it.
  Run prep from the checkout it prepares (the cache is `./cache` of the repository root; the writer's children are
  given the editor's cache directory).
- **Wide gates, after the last change they cover.** The commands are the ones #107 and #111 ran. The record-taking
  ones (the determinism switches below and the contact runs) read prepared records
  (`game/Content/SCPrepared/<scenario>.json`, written by prep, not in git), so those scenarios are prepared on the
  head first; the bare determinism run (the corpus) and the cost test (its own packs) need no prep.
  - **Rules changed** (a crate of the replay workspace, `scripts/build_linux.sh`'s list, or the corpus):
    `scripts/check_determinism.ps1`, the corpus on Windows and Arch. Its switches add the real-content witnesses, each
    needed when its code changed:
    - `-QuantumRoute game/Content/SCPrepared/phase1_route.json` for the quantum leg or the world it crosses (WP-F6 §12);
    - `-WalkC2 game/Content/SCPrepared/c2_hangar.json` for the motor, its queries, doors, lifts or the broad phase
      (WP-F8 §9.3): the 10-minute walk starts from the exit feet in the record's `player_start`, which `c2_hangar`
      records (`exit_witness`);
    - `-Landing game/Content/SCPrepared/phase1_route.json,game/Content/SCPrepared/phase1_clearance.json` for
      `landing/` or content admission (WP-F7 §16 PR 1).
  - **The motor or its queries changed:** the cost measurement, 25 µs p99 per walker-tick (WP-F8 §10 "Cost"), in
    release: `cargo test --release -p uc-rules --test walk_real -- --ignored --nocapture cost`, on packs written as
    that test's header says (`UC_C2_HANGAR_PACKS`). The test asserts nothing about the target and passes without
    packs: the run counts only if it prints the `µs per walker-tick … p99` line (p99 ≤ 25) and no `no prepared
    c2_hangar packs: skipped` line; quote that line in the PR. `scripts/test.ps1` has no release switch, so this one
    is run directly; it has no Arch run yet.
  - **Placement or contact changed:** `scripts/contact_gate.ps1` (default `-Scenario c2_hangar`), and the clearance
    runs `-Scenario phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2` (and `1`) and `-Vehicle DRAK_Golem
    -Environment 0` (WP-F8 §8). `-RulesOnly` leaves out the Unreal half and is not the gate.

## Working rules

- Every WP = one branch `wp/<id>-<slug>` → PR → squash into `main`. Cross-review by
  the other model (Codex ⇄ Opus 5.5) before merge.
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
