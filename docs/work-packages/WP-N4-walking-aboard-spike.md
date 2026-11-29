# WP-N4 — Walking aboard a moving ship (spike)

**Goal:** decide whether CharacterMovement can carry walking aboard a moving ship when, on the walking player's
client, the ship is held fixed in position and orientation and the rest of the universe moves. Phase 0 of D20; gate
**Walking** (`docs/04-persistent-universe.md` §6). If the gate fails, the plan switches to a frame-local capsule motor
in Rust (§2.2).

## Inputs

- `docs/04-persistent-universe.md` §2.2; `docs/pu/studies/fable-cross.md` (D2) and `astra-cross.md` (D2) for the
  thresholds and the reasoning.
- Orrery spike #1045 (`out/orrery/docs/spikes/1045-moving-interiors/README.md`, results under `results/`): the
  moving-deck CMC variant measured 833 mm p50 drift at 50 m/s; this spike tests a configuration #1045 did not.
- UnrealCitizen: `plugins/SCBridge/Source/SCBridge/Private/SCFirstPersonCharacter.cpp` (world-Z capsule probes,
  recovery, lift detection), `SCSeatRuntime.cpp`, `SCLift.cpp`; the prepared `c2_hangar` scenario.
- Engine constraint: static components cannot attach to a non-static parent outside construction scripts
  (`Engine/Source/Runtime/Engine/Private/Components/SceneComponent.cpp:2380`).

## Scope

1. A universe root that moves and rotates each frame while the walker's ship stays fixed in the Unreal world.
2. A **synthetic exterior**: a station and a terrain patch generated for the test, clearly labelled as a test fixture,
   never used as game content (owner, 2026-11-29). Exterior components movable as the engine requires.
3. Scripted ship motion up to 500 m/s with 5°/s roll, once in open space and once 200 m above the synthetic terrain and
   past the synthetic station; a matched stationary control run.
4. A second view (second PIE client or a recorded observer) that places the walker from its frame-local pose.
5. A scripted **frame switch** fixture owned by this spike: the walker steps from the ship deck onto the synthetic
   station deck (or back) while the ship is docked; a spike-local frame id and pose epoch increment at the switch, and
   pose samples carry the epoch, so stale samples from the old frame can be counted. (WP-N5 owns the real grant path.)

## Verification (pass, all of)

- ≤ 1 cm p99 additional ship-relative capsule error against the stationary control over a 10-minute corridor loop;
  lift, ladder, door and seat automation green without edits to their logic; zero stale-epoch applications or duplicate
  transitions on a frame switch.
- Game-thread cost of the root move ≤ 1 ms p99; rendered frame time ≤ +10 % p99 against the control; no visible Lumen,
  shadow or terrain discontinuity in captured frames.
- The observer sees the walker within 50 mm of the sender's frame-local pose.

Any failure: record it and recommend the capsule-motor path; do not tune past the gate. **A documented failure is a
valid Phase 0 verdict** (`docs/04-persistent-universe.md` §6): it selects the Rust capsule motor as a Phase 1 work
package. Write the verdict and its measurements to `viewer/verification/WP-N4.md` or the PR description.

Dependencies: none (scripted ship motion; no `ucsim` needed).

## Out of scope

Real terrain (WP-N7), networking, flight rules.

## Result

§6 criteria pass, the full brief fails (outward frame time over terrain +20–22 % p99; the linear observer's 53 mm on the
ladder exit, fixed with velocity-carrying samples) — 2026-11-29, after the cross-review: `viewer/verification/WP-N4.md`.
The Rust capsule motor follows as a Phase 1 work package. The fixture is
`game/Source/UnrealCitizen/Private/WalkSpike/` (behind `uc.WalkSpike.Enable` / `-UCWalkSpike`), the driver
`game/scripts/rpc/walk-spike.ps1`, the comparison `game/scripts/rpc/walk-spike-compare.ps1`.
