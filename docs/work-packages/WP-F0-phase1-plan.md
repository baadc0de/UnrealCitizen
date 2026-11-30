# WP-F0 — Phase 1 plan: single player on the canonical core

Phase 1 of the persistent universe (`docs/04-persistent-universe.md` §6): entity registry by persistent id, typed flight
data, 6-DOF space flight, pad spawn, quantum leg, atmosphere, landing on one body. **Gate:** station → quantum → land →
walk out; replay hashes equal on Windows and Linux; data-matched acceleration and top speed.

**Start condition.** Phase 0 is open on the Shipping half of Lifetime (§6). These packages start when the owner waives
that half or a Shipping package runs it. Until then this plan and the briefs are the only Phase 1 work.

The route and ships are the owner's (§8): the Drake Golem from HUR-L1 Green Glade Station to Lorville on Hurston,
touching down on Lorville's authored pads with the game-derived coarse elevation map for the approach. The C2 and the
Gladius serve the data-match tests.

Each package gets its own brief (`WP-F<n>-<slug>.md`) when it starts, its own branch and PR, and cross-review as usual.
Every constant a package brings in is settled in the §4 register; game values come from DataCore or the archive, never
from code.

## Packages

| WP | Goal | Scope | Needs | Register (§4) | Exit check |
| --- | --- | --- | --- | --- | --- |
| **F1** Entity registry, ABI v3 | Replace the fixture's two bodies (`uc-rules/src/lib.rs:15`) with a registry keyed by persistent id with generations, a frame tree and full poses; the ABI is one-dimensional today (`ucsim/src/records.rs:107,165`: `delta_vx_mm_s`, `x_mm`) | `uc-protocol`, `uc-core` (executor, quantize), `uc-rules` dispatch skeleton with empty modules for F4–F8, `ucsim` (records, session, checkpoint), `game/…/Sim/`; a read-only content view into `step`; an authoritative create command (closes WP-N5's open item: ad hoc ships have no identity) | — | frame and id widths: adopt; orientation slot reserved for F4 | Corpus re-baselined with many entities, frame changes and checkpoint/restore; `scripts/check_determinism.ps1` equal on both targets; an ABI v2 client is refused before play |
| **F2** Typed flight data | Prep extracts typed flight and quantum-drive records into a versioned flight section of the simulation pack; game code holds no constants | `crates/scviewer-core/src/flight_data.rs`, `crates/uc-pack/src/flight.rs`, the prep's simulation-pack step | WP-N3 (`docs/pu/data-inventory.md` §1–2) | — | Pack sections for the Golem, C2 and Gladius: equal digests on both targets; an archive test reproduces N3's tables field by field; the reference acceleration and top speed the gate compares against are published here |
| **F3** World pack | Frame chain (star → Hurston → Lorville, star → L1 → Green Glade), body parameters, placed landing areas, quantum destinations, the coarse elevation map | A StarBreaker reader for `LandingArea` / `PlanetAreaEntity` (skipped today, `socpak.rs`; on a `scviewer/<topic>` branch, upstreamed under WP-D1), `crates/uc-pack/src/world.rs`, `scviewer-core` world pack | N3 (M1–M6), WP-N7 (`docs/pu/planet-data.md`) | pack geometry is `i32` per frame (±2,147 km): frame placements need `i64` (Hurston lies ≈ 12.85 million km out) | Equal digests on both targets; Green Glade's pad pose equals N3 M5; the elevation registration reproduces N7's controls (r 0.9631 / 0.9793) |
| **F4** 6-DOF flight rules | A 6-DOF flight model in `uc-rules`, driven by pilot demand under the `FlightControl` fence (`uc-rules/src/grants.rs`), limits from F2 | `crates/uc-rules/src/flight.rs`; swept fast-approach contact on `contact.rs` | F1, F2 | orientation and angular-rate quanta (new design); the 1 mm/s velocity lattice's docking-creep condition; flight feel at 60 Hz | Docking creep: 1–30 mm/s per axis, rotated, slow reversals, 10 minutes, within one quantum of exact travel and never stalled; acceleration and top speed of all three ships equal F2's references within a tolerance registered before the run; corpus equal on both targets; µs per entity-tick recorded against §2.4's 3 µs |
| **F5** Gravity, atmosphere, body frame | Hurston's gravity, spin, atmosphere boundary and drag/lift from aero surfaces; the station hangar's artificial gravity; frame transitions from space into the rotating body frame | `crates/uc-rules/src/environment.rs` | F1, F3 | — | Free fall and terminal speed match the declared laws; a body-fixed pad returns to its pose after one rotation; each frame crossing committed once in the corpus |
| **F6** Quantum leg | Spool, calibration, acceleration stages, cruise, braking, cooldown; progress along a route identity, not through cells | `crates/uc-rules/src/quantum.rs` | F3, F4 | quantum progress along a route (row 179); the 27-cell neighbourhood stays deferred | Green Glade → Hurston arrival reproducible to the tick; the arrival crossing evented once; no per-cell work in transit |
| **F7** Pad spawn, departure, approach, touchdown | The Golem spawned on a Green Glade pad under the Pad grant; departure; approach clear of the coarse elevation map; touchdown in an authored Lorville landing area on the gear support points (`docs/pu/simulation-pack.md`) | `crates/uc-rules/src/landing.rs`; the contact gate (`uc-conformance/src/gate.rs`) extended | F3, F4, F5 | Contact-gate tolerances kept | `scripts/contact_gate.ps1`: zero disagreements on the Green Glade pad and the Lorville landing area |
| **F8** Rust capsule motor | Walking aboard moves from CharacterMovement to a frame-local Rust capsule; walking samples carry velocity (WP-N4's recommendation, `viewer/verification/WP-N4.md`) | `crates/uc-rules/src/walk.rs` (`contact.rs` capsule); Unreal: first person, lifts, ladders, seats, the grant subsystem | F1 | walking samples (deferred to Phase 1): rate re-set; registrar retention bounded (`ucsim/src/registrar.rs` keeps every admission) | Lift, ladder, door and seat automation green; ship → hangar frame switch with zero stale-epoch applications; observer within 50 mm; registrar memory bounded over an hour |
| **F9** Presentation and input | Flight and quantum input become commands; publications drive the ship, thruster effects (WP-M4) and the HUD; Unreal's origin follows the player's frame; nothing flows back into simulation state (§3) | `game/Source/UnrealCitizen/Private/Flight/` (new), the sim subsystem and tick hooks | F1 (ABI), then F4–F7 | — | The trip flyable in PIE; game-thread bridge cost ≤ 1 ms p99; frame time recorded against the N4 control |
| **F10** Scenario and content | A scenario across environments: the Green Glade exterior, a Lorville top hangar, a Hurston surface mesh from the elevation map (today every scenario has one environment) | `game/Config/Scenarios/`, the scenario subsystem, the prep commandlet | N3, N7 | — | Prep writes every level and pack; their digests recorded in the scenario's prepared record |
| **F11** Phase 1 gate | The scripted trip end to end in the corpus, in `uc-bot` on Windows and Linux, and in the game through `/sim` routes and an RPC driver | `scripts/check_determinism.ps1`, `scripts/build_linux.ps1` (its crate list grows), `game/scripts/rpc/`, `viewer/verification/WP-F11.md` | all | — | **The Phase 1 gate**: station → quantum → land → walk out; equal hashes and receipts on both targets; the acceleration and top-speed table against F2's references |

## Order

- **Wave 1:** F1, F2, F3, F10 in parallel (disjoint files; the only shared edits are module lines in
  `uc-pack/src/lib.rs`, settled by merge order). F11's runner skeleton and the Linux crate list start here.
- **Wave 2:** F4 (F1, F2), F5 (F1, F3) and F8 (F1) in parallel, each in its own `uc-rules` module and corpus files
  (F1 lands the dispatch skeleton). F9 starts once F1's ABI exists.
- **Wave 3:** F6 (F3, F4) and F7 (F3, F4, F5).
- **Last:** F11 runs the gate.

Cargo builds stay one at a time across agents, so the parallel packages share that lock; UE builds are the second lock.

## Owner decisions (with recommendations)

1. **Start condition.** Waive the Shipping half of Lifetime, or run a Shipping package first. *Recommendation:* a
   Shipping package of `c2_hangar` when convenient; it is one run, and the waiver costs the only Shipping evidence.
2. **Declared models where the data is silent** (quantum braking and stage transitions, atmospheric density against
   altitude, the gravity decay law; N3 §4, `planet-data.md`). *Recommendation:* allow them, labelled as declared in the
   register with their source, as N7 did for the surface.
3. **Flight model.** An IFCS-envelope controller (the data gives speed, acceleration and angular limits) or rigid-body
   torque (needs a centre of mass and inertia the data does not have; N3 §4). *Recommendation:* the envelope controller.
4. **What "data-matched" means.** Values derived from DataCore records, or measured in the live game.
   *Recommendation:* DataCore-derived for the gate; an in-game capture (the owner's reference-capture route) as a later
   check if the two disagree in feel. Note that `linearMaxAcceleration` reads 400 for all three ships while the C2's
   thrust over mass gives 68 m/s² (N3 §1): the gate needs one declared rule for which value is the reference.
5. **Departure and arrival places.** Green Glade's exterior pad (N3 M5) or an instanced hangar; which Lorville top
   hangar. *Recommendation:* the exterior pad (its pose is already matched) and the Lorville top hangar whose chain N3
   resolved.
6. **Scope cuts.** Hurston shown as the coarse mesh plus the hangar (no Lorville city geometry); quantum fuel left out
   (its conversion is unresolved, N3 §2); the C2 and Gladius only in the data-match tests. *Recommendation:* all three.

The data answers the rest during F2 and F3: the active controller and thrust profile, thrust axes from mounts, the unit
and epoch of Hurston's rotation, the atmospheric pressure unit, gravity outside Green Glade, the Lorville quantum
marker and arrival geometry, and the Lorville hangar → city → body transform chain.

## Risks

- **The ABI change touches everything.** It is one-dimensional today, so every consumer and every corpus hash changes
  in F1; WP-N2 requires hashes reviewed together with the rule change.
- **"Data-matched" is partly a modelling claim** (decision 4): inertia, the active profile and quantum braking are open.
- **Approach clearance is coarse.** Elevation texels are about 5 × 3 km with 146–219 m RMS residuals (N7); with no
  metre-scale ground (§8) the corridor needs a wide margin, and touchdown relies on the authored landing area.
- **Presentation cost.** Moving the exterior cost +20–22 % p99 frame time over terrain (§2.2); collidable exterior
  content about 4.7 µs per body.
- **Floating-point in the rules.** `contact.rs` already uses f64 with libm; orientation, drag and gravity add
  transcendental maths under §3's no-FMA contract, checked by the determinism script.
- **Unbounded registrar retention** (F8): the N1 gate run already held 6,376–7,237 requests.
- **Disk.** About 55 GB free; a multi-environment scenario adds prepared levels.
