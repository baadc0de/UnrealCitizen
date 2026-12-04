# WP-N6 — Simulation pack and the contact comparison

**Goal:** the prep step writes a versioned **simulation pack** next to the cooked Unreal assets, loadable by the Rust
core on Windows and Linux without Unreal; and Unreal and Linux agree on scripted contact outcomes for two real assets.
Phase 0 of D20; gate **Contact** (`docs/04-persistent-universe.md` §6). Depends on WP-N1 and WP-N2.

## Inputs

- `docs/04-persistent-universe.md` §3, §7 (what the pack must carry for bots).
- Prep: `game/Source/UnrealCitizenEditor/Private/SCPrepareCommandlet.cpp` (vehicles and gears today); collision classes
  (`docs/work-packages/WP-P3-game-collision.md`; pawn and visibility geometry are distinct).
- Orrery spike #1044 (`out/orrery/docs/spikes/1044-one-body-cook/README.md`): ray comparison method and its 1 mm p99
  control on a synthetic body; `crates/onebody_collision_trace`.
- Prep runs at the agent's discretion (owner, 2026-11-29).

## Scope

1. Pack format: versioned, with a content digest; per ship and station: collision for contact (hull sweep shape,
   landing-gear support points, door apertures, deck collision), seat and pad poses, frame data. Its own canonical codec
   (not native C layout). Game values come from the package and DataCore, never constants.
2. Prep writes the pack for the prepared scenarios (`c2_hangar`, `golem_showcase`); the Rust core loads it on both
   targets and rejects a mismatched digest.
3. A contact query set in `uc-rules` (sweeps and support queries against the pack) and the same queries through Unreal
   collision on the cooked assets.

## Verification

- **Contact gate:** for two real assets (C2 deck with an animated ramp or door; a landing surface), compare swept
  contacts, hit object, normal, clearance and landed/blocked decisions through scripted motion: zero disagreements on
  discrete outcomes; geometric tolerances agreed from asset scale before the run.
- The pack loads on Windows and in Arch with identical digests.

## Rust implementation (N6a)

[Pack v1, writer, loader and probe commands](../pu/simulation-pack.md). The ignored live test uses the vehicle and environment selected by the `c2_hangar` scenario. The Windows and Arch replay workspaces share the checked-in synthetic controls. The prep hook and Unreal comparison are N6b.

## Prep hook and Contact gate (N6b)

The prep step writes `<level>.ucpack` beside the vehicle's and the environment's prepared levels with the N6a writer, and
records both content digests in `Content/SCPrepared/<scenario>.json`
([simulation pack: from the prep step](../pu/simulation-pack.md#from-the-prep-step-n6b)). `scripts/contact_gate.ps1`
runs the gate ([contact gate](../pu/simulation-pack.md#contact-gate-n6b)): the rules' outcomes on Windows and in Arch,
Unreal's outcomes in the prepared scenario, and the comparison under the tolerances registered in
`viewer/verification/WP-N6.md` before the first run. The record holds the results.

## Out of scope

Terrain from game data (WP-N7), networking.
