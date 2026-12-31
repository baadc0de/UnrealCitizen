# UnrealCitizen — agent instructions

For looking up, not for reading first: `docs/02-implementation-plan.md` (what we are building, the decisions), `docs/work-packages/` (the briefs), `docs/development/` (building,
testing, prep). A change in `vendor/StarBreaker` keeps the rules of `vendor/StarBreaker/AGENTS.md`.

## Layout

- `vendor/StarBreaker/` — upstream toolkit, **git submodule, pinned**. Our patches
  go on branches named `scviewer/<topic>` inside the submodule and are upstreamed
  (WP-D1). Never edit it without a branch; never commit `Co-Authored-By` trailers
  inside the submodule (upstream rule). The superproject follows this repo's rules.
- `crates/` — our Rust (`scviewer-core`, `scviewer-cli`, `scbridge-ffi`), and from the persistent-universe pivot (D20,
  `docs/04-persistent-universe.md`) the deterministic core: `uc-pack` (the simulation pack format), `uc-rules` (the
  rules), `ucsim` (the session and its C ABI), `uc-conformance` (the corpus and the gates' rules side), `uc-bot`,
  `uc-world-walk`, and `uc-core` and `uc-protocol`, copied from Orrery. The numbers these allocate (section kinds,
  commands, capability bits, versions): `docs/pu/allocations.md`. `uc-valley` bakes generated terrain, scatter and contact packs.
  `uc-planet` generates round-body ground and weather (`sky`) from a seed, outside the rules digest.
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
  round planets (`06-round-planets.md`, D25), sky and weather (`07-sky-and-weather.md`, D26),
  game mechanics (`game/`),
  `work-packages/` briefs.
- `scripts/` — the nightly run (`nightly.ps1`), the gates (`test.ps1`, `ue_tests.ps1`, `check_determinism.ps1`, `contact_gate.ps1`), the builds
  (`build_ffi`, `build_linux`, `install_dlss`), `lib/affected.ps1` (the change selection the test scripts share),
  `starbreaker.sh` (build + run vendored CLI), `glbinfo.py` and the `verify_*` / `check_*` helpers.
- `out/` — exports (gitignored). Scratch belongs in the session scratchpad.

## Game data

- Star Citizen LIVE **5.0**, the version that `scripts/game_pin.json` names (the nightly run's gate `game` compares; after an
  update of the game: `docs/development/game-update.md`). Studies and citations from before 2026-12-29 are about 4.10.2.
- The installed game's `Data.p4k` (about 154 GB; on the development machine the launcher's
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

What everybody needs. Tools, disk, target directories, Linux and packaging in detail: `docs/development/building.md`.

- **At most two cargo builds at once across all agents** (the owner, 2026-12-28), each in a checkout of its own, the second only with memory to spare; one Unreal build at a time; cargo
  and Unreal builds may overlap. **No build, editor or export of anybody else runs while the nightly run or a cost measurement (`scripts/cost.ps1`) is going.** Times measured beside
  another build count for nothing.
- Each checkout builds into its own `./target`; every script honours `CARGO_TARGET_DIR`. `cargo build` in debug; release only for shipping and `scripts/cost.ps1`. Never a blind
  `cargo clean`: `scripts/prune_target.ps1`.
- Unreal: **the SCViewer fork of Unreal Engine 6, built from source, is the only engine** (`C:\Users\bojan\UnrealEngine-6-src`, branch `scviewer/6.x`, the commit in
  `scripts/engine_pin.json`; plan D24). Its sources are read, not written: an engine change is a task of its own (WP-U6 section 6, WP-E1), reviewed before it is built. **No agent
  publishes an engine branch or makes a fork public.**
  `C:\Users\bojan\UnrealEngine-6-src\Engine\Build\BatchFiles\Build.bat SCViewerEditor Win64 Development -Project=<abs>\viewer\SCViewer.uproject -WaitMutex`
  (game: `UnrealCitizenEditor`, `game\UnrealCitizen.uproject`). The bridge library: `scripts/build_ffi.ps1`; the rules library: `game/scripts/build_ucsim.ps1`; DLSS: `scripts/install_dlss.ps1`.
- User-facing code goes in the Runtime module. A feature that changes the picture or the sound may not exist only behind `WITH_EDITOR`: either prep persists its result or it is off in
  every build. Runtime-only state that is rebuilt when a prepared level loads is listed with its cost in `docs/work-packages/WP-C1-cooked-hangars.md`; the list is empty by default.
- Prep (`-run=SCPrepare`) needs no permission, but the nightly run does it: only when the task is about a prepared level, and only the scenarios it needs (`docs/development/prep.md`). **Packaging only on the owner's request.**

## Process

The owner's rules. Where another document asks for more checks, this section counts. The aim (2026-12-28): a change gets to `main` as fast and with as few tokens as possible; what it
breaks all the same, the nightly run finds, and it is repaired the next day.

**From the card to the merge**

1. **Read** the card, its brief and the code. The documents under `docs/` are for looking up: open the part that the task needs, not the whole.
2. **Write**, with a test that fails without the change. Run what can fail for it and nothing else: the changed target compiles; one Rust test binary
   (`scripts/test.ps1 -Package <crate> -Test <file>`); the editor tests of what changed (`scripts/ue_tests.ps1 -Filter <tests>`, or `-Fast`); a changed script's own test;
   `python scripts/check_docs.py` for documents. One witness is enough (a ship, a place, a picture); a count over all vehicles only where the task is about all of them.
   **Not run**, unless the task is about it: `-Full` of either script, prep, GPU tests, the determinism, cost and contact gates, an engine build.
3. **Hand over** on current `main`: a report of at most 300 words (what works now, what ran on which commit, what a reviewer should look at, P3 findings one line each).
4. **One review** of the whole pull request by another model than the author's, ending in `VERDICT: merge` or `VERDICT: changes`. P1 (loses work, wrong results for everybody, a crash)
   and P2 (a realistic wrong result) are fixed. The second look, only after a P1 or P2, reads the fixes and what they touch. When it finds another, that fix alone is looked at
   once more; a part that fails there leaves the pull request, and the owner is told. Documents and comments alone need no review.
5. **Merge** on `VERDICT: merge` with no P1 or P2 open. What ran on a commit with the same files is not run again. When `plugins/` changed, both editor targets compile on the
   head: a `main` that does not compile costs the whole night. The description says in a few lines what is new, what ran on which commit, and what is left to the night.

**P3 findings are not fixed unasked**, one's own neither: they go to the triage card of board #4 with place, effect and cost, and the owner decides. More work that turns up is a card,
not a part of the task. A tool that one person runs on one machine refuses an unusual state in one line; it does not handle it.

**The nightly run** (`scripts/nightly.ps1`, `docs/development/testing.md`) runs every gate once on what is on `main`, in a clone of its own (`<checkout>-nightly`), when the machine is on:
it is not woken, and a missed night is not made up for. A night that verifies a changed viewer publishes a date-stamped GitHub prerelease. Nobody touches the engine checkout meanwhile. After a failure an agent that only reads adds a triage: cause, commit, severity,
repair (`scripts/nightly_triage.md`). Both are on the card "Nightly gates" of board #4. **A session that starts looks at that card.** Each regression gets a card; a P1 or P2 is the next
task, before anything new: repaired, or the commit reverted when the repair is not small. A gate that is added or changed is changed in the script's table in the same pull request.

**Boards.** [#2, the Model Viewer](https://github.com/users/baadc0de/projects/2), [#3, the Persistent Universe](https://github.com/users/baadc0de/projects/3) (the game),
[#4, Engine and Tooling](https://github.com/users/baadc0de/projects/4) (engine fork, StarBreaker and import, scripts, the process). A task that fits none: ask the owner.

- A task is a card before anybody works on it: what, where it comes from, what done means, the check that shows it, the agent that has it, what it waits for. The session that hands it
  out moves it. Whoever opens a pull request puts it on the same board.
- A card has one writer, the session that has its task; read it just before you write, an edit replaces the whole text.
- The field Iteration (two weeks each) goes with the status: the current one for in progress, in review and done; the next one for Ready (the current one for what is to be done next);
  none for the backlog and for cards that report or collect. The first session of a new iteration moves the unfinished items into it.

## Testing: the fast loop

The commands; everything else about the tools and the gates: `docs/development/testing.md`.

| What changed | Run |
|---|---|
| A Rust crate | `scripts/test.ps1 -Package <crate> -Test <file>` (or `-Lib`): builds one test binary |
| More than one crate | `scripts/test.ps1`: the crates that the change reaches, without the long tests and the archive's |
| C++ | `scripts/ue_tests.ps1 -Project viewer\|game -NoRebuild -Filter 'SCBridge.X+SCBridge.Y'` after a build, or `-Fast`: the tests that the changed files reach, without the slow ones |
| A test that reads the archive | by name: `scripts/test.ps1 -Profile archive -Package <crate> -Test <file> -Pass '--run-ignored only'`; the `live_*` tests with `-Profile default` and no `-Pass` |
| Documents | `python scripts/check_docs.py` |

A new test takes less than a second. One that exports from the archive or plays a whole session goes on the list `$nightlyTests` in `scripts/ue_tests.ps1`. A test that returns early
for want of something says `<TAG> ... skipped` and stands in `scripts/lib/prerequisite_exits.psd1`. A script that runs the editor goes through `Invoke-Editor`.

## Working rules

- Every WP = one branch `wp/<id>-<slug>` → PR → squash into `main`. The reviewer is Codex Terra, Antigravity (`agy`) or Claude, never the author's model; Codex Astra only for what has
  pictures or a graphic style to judge.
- Rust files start with a `//!` module header. Tests first for bug fixes.
- Docs change in the same PR as the contract they describe.
- A change to the rules digest's inputs (the `.rs` files under `src` of `uc-pack`, `uc-protocol`, `uc-core` and
  `uc-rules`, and their manifests; `uc-rules/build.rs`) that keeps results still changes the digest and so invalidates
  stored checkpoints: allowed without a version bump in Phase 1; its PR states "digest changes, version and corpus unchanged"
  (`docs/04-persistent-universe.md` §3).
- Commits in this repo end with the attribution trailer the harness prescribes;
  commits inside `vendor/StarBreaker` carry none.
- Use `uv run python` for project Python; `python3 -I` when reading untrusted/exported data.
