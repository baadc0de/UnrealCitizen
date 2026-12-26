# Work-package briefs

One file per work package. A brief is handed to its agent **verbatim**; it must be
self-contained (goal, inputs, files, done-criteria, verification). The dispatcher
prepends only: current commit, branch name, and anything learned since the brief
was written. Agent assignment and ordering live in `docs/02-implementation-plan.md`.

Dropped on 2026-11-09 when the viewer became UE-native: WP-A1..A3 (Tauri/three.js) and
WP-U4 (merged into WP-R4 + WP-V1). Added the same day for the standalone-app and
first-person requirements: WP-P1, WP-S1; WP-U0 gained the build-path spike. Added for
the local-file-cache requirement: WP-C1 (layer 2), with layer 1 folded into WP-R1.

Added on 2026-11-20 for the mobiGlas ship features: WP-M1 (Ship Link) and WP-M2 (Garage).

Added on 2026-11-26 for ground truth from the real game: WP-Q2 (game reference capture by computer use).

Added on 2026-11-29 for the persistent-universe pivot (D20, `docs/04-persistent-universe.md`), Phase 0: WP-N1 (`ucsim`
session ABI), WP-N2 (Windows/Linux determinism), WP-N3 (flight and frame data inventory), WP-N4 (walking aboard
spike), WP-N5 (fenced grants), WP-N6 (simulation pack and contact), WP-N7 (planet data spike). WP-N0 is the plan record
itself.

Declared on 2026-11-29: the game direction (D23, `docs/05-game-direction.md`). WP-W0 is that record. WP-W1 … W5 are
proposed in its §12 and have no briefs yet.

Phase 1 (the F series; `WP-F0-phase1-plan.md` is the plan), as of 2026-12-04: F1 to F6 and F10 are merged (F6's PR 3
waits on an owner choice); F7 PR 1 and F8 PRs 1–2 are merged, and the Part B sections of those two briefs are
reserved designs that are reviewed again before their PRs start; F9 PR 1 is in review on `wp/F9-presentation`; F11
is not briefed. Also added since: WP-O1 (the repository split), WP-E1 (engine-fork features), WP-U6 (the engine fork
on Unreal Engine 6's `ue6-main`: licence, port, upstream sync, Scene Graph and Verse). Every number a brief
allocates (section kinds, commands, capability bits, versions) is in `docs/pu/allocations.md`; the status of each
package is the PU-1 row of `docs/02-implementation-plan.md`.

Common preamble every agent receives:

> You are working in the repository root (or the worktree you were given).
> Read `AGENTS.md`, `docs/01-starbreaker-analysis.md`, `docs/02-implementation-plan.md`
> and `vendor/StarBreaker/AGENTS.md` first. Game data: as `AGENTS.md` "Game data" (the installed
> Star Citizen LIVE 4.10.2 archive, auto-discovered; never set `SC_DATA_P4K`). Only one agent may
> run a cargo build at a time, tests included; if the orchestrator has not told you the build lock is
> yours, prepare the change and ask. Write exports to `./out/` (gitignored). Report:
> what changed, the exact verification commands you ran and their output, open
> issues as `TODO(WP-xx)` lines.
