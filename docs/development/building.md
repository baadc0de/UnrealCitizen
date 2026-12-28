# Building: the details

For looking up. The rules that everybody needs are in `AGENTS.md`, "Building".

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
