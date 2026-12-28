# WP-F0 — Phase 1 plan: single player on the canonical core

Phase 1 of the persistent universe (`docs/04-persistent-universe.md` §6): entity registry by persistent id, typed flight
data, 6-DOF space flight, pad spawn, quantum leg, atmosphere, landing on one body. **Gate:** station → quantum → land →
walk out; replay hashes equal on Windows and Linux; data-matched top speeds and angular acceleration limit on the reference model (F2 R1–R3, R7), with linear accelerations and angular rates reported (R4–R6) (decision 4, D21).

**Start condition.** Met 2026-11-30: the Shipping half of Lifetime passed on a Shipping package of `c2_hangar` (§6,
`viewer/verification/WP-N1.md`), which closes Phase 0.

The route and ships are the owner's (§8): the Drake Golem from HUR-L1 Green Glade Station to Lorville on Hurston,
touching down on Lorville's authored pads with the game-derived coarse elevation map for the approach. The C2 is the
large-hangar clearance case (§8; the large station hangar and the Lorville XL top hangar, `docs/pu/data-inventory.md`
"Flight selection": its 94 m axis exceeds the medium exterior pad's 88 m, so approach, door, gear and elevator clearance
need a swept-geometry test). The Gladius and the C2 also serve the data-match tests.

Each package gets its own brief (`WP-F<n>-<slug>.md`) when it starts, its own branch and PR, and cross-review as usual.
Every constant a package brings in is settled in the §4 register; game values come from DataCore or the archive, never
from code.

## Packages

| WP | Goal | Scope | Needs | Register (§4) | Exit check |
| --- | --- | --- | --- | --- | --- |
| **F1** Entity registry, ABI v3 | Replace the fixture's two bodies (`uc-rules/src/lib.rs:15`) with a registry keyed by persistent id with generations, a frame tree and full poses; the ABI is one-dimensional today (`ucsim/src/records.rs:107,165`: `delta_vx_mm_s`, `x_mm`) | `uc-protocol`, `uc-core` (executor, quantize), `uc-rules` dispatch skeleton with empty modules for F4–F8, `ucsim` (records, session, checkpoint), `game/…/Sim/`; a read-only content view into `step`; an authoritative create command, its receipt contract and recovery queries (the game's ship identity, WP-N5's open item, moves to F9, which loads the scenario bundle) | — | frame and id widths: adopt; orientation slot reserved for F4 | Corpus re-baselined with many entities, frame changes and checkpoint/restore; `scripts/check_determinism.ps1` equal on both targets; an ABI v2 client is refused before play |
| **F2** Typed flight data and pack schema | Prep extracts typed flight, aero-surface and quantum-drive records into a versioned flight section of the simulation pack; game code holds no constants. F2 **owns the pack schema, writer and the prep's simulation-pack step**: a new wire version (`docs/pu/simulation-pack.md`) with several vehicle and environment sections and a world section, landed first so F3 and F10 build on it | `crates/scviewer-core/src/flight_data.rs`, `crates/uc-pack/` (format, writer, `flight.rs`), the prep's simulation-pack step (`SCPrepareCommandlet.cpp`) | WP-N3 (`docs/pu/data-inventory.md` §1–2) | — | Pack sections for the Golem, C2 and Gladius: equal digests on both targets; an archive test reproduces N3's tables field by field. **The data-match reference** (decision 4): for each ship, the mode (SCM, boost, afterburner profile), load, the record fields used and the derivation of acceleration and top speed, with the acceptance tolerance, written in F2's brief and approved by the owner before F4 runs; where N3 leaves the active profile or the achievable acceleration open, the brief says which declared rule decides. Every assumption the reference shares with the model is listed with its source record; one without a source makes its rows **provisional** (reported, not gating) until an independent check (the owner's in-game reference capture) confirms it. Each tolerance is justified from the data's own resolution (the lattice quantum, the records' precision, unit uncertainty), not chosen to fit a run |
| **F3** World pack | Frame chain (star → Hurston → Lorville, star → L1 → Green Glade), body parameters, placed landing areas, quantum destinations, the coarse elevation map; investigates what N3/N7 leave open (Hurston's rotation unit and epoch, the atmospheric pressure unit, gravity outside Green Glade, the Lorville quantum marker and arrival geometry, the full Lorville hangar → city → body placement chain, of which N3 M6 traces only the hangar to its base landing area); what stays unknown becomes a declared model (decision 2) or an owner question | A StarBreaker reader for `LandingArea` / `PlanetAreaEntity` (skipped today, `socpak.rs`; on a `scviewer/<topic>` branch, upstreamed under WP-D1), `crates/uc-pack/src/world.rs` on F2's schema, `scviewer-core` world pack | F2's schema, N3 (M1–M6), WP-N7 (`docs/pu/planet-data.md`) | pack geometry is `i32` per frame (±2,147 km): frame placements need `i64` (Hurston lies ≈ 12.85 million km out) | Equal digests on both targets; Green Glade's pad pose equals N3 M5; the elevation registration reproduces N7's controls (r 0.9631 / 0.9793) |
| **F4** 6-DOF flight rules | The flight-model seam (below) and the **reference model** behind it: 6-DOF flight in `uc-rules`, driven by pilot demand under the `FlightControl` fence (`uc-rules/src/grants.rs`), limits from F2's flight section | `crates/uc-rules/src/flight/` (the seam, then the reference model); swept fast-approach contact on `contact.rs` | F1, F2 | orientation and angular-rate quanta (new design); the 1 mm/s velocity lattice's docking-creep condition; flight feel at 60 Hz | Docking creep: 1–30 mm/s per axis, rotated, slow reversals, 10 minutes, within one quantum of exact travel and never stalled; on the reference model, F2's gating rows (R1–R3 top speeds, R7 angular acceleration limit) pass for all three ships within F2's tolerances, and its provisional rows (R4–R6) are reported (decision 4); the seam's substitute-model test ("Flight-model seam"); corpus equal on both targets; µs per entity-tick recorded against §2.4's 3 µs |
| **F5** Gravity, atmosphere, body frame | Hurston's gravity, spin, atmosphere boundary and density, offered to the flight model as an environment sample; the reference model's drag and lift from the flight controller's `AerodynamicsParams` (the client's whole-ship law, flight schema 2; WP-F5 §5), not from its aero surfaces, inside the flight module behind the seam; the station hangar's artificial gravity; frame transitions from space into the rotating body frame | `crates/uc-rules/src/environment.rs`; the reference model's aero in `crates/uc-rules/src/flight/` | F1, F2 (aero contract), F3 | — | Free fall and terminal speed match the declared laws; a body-fixed pad returns to its pose after one rotation; each frame crossing committed once in the corpus; crossings are decided by each tick's end position, and a chord through a grid within one tick is not a crossing (WP-F5 §2.5, declared) |
| **F6** Quantum leg | Spool, calibration, acceleration stages, cruise, braking, cooldown; progress along a route identity, not through cells | `crates/uc-rules/src/quantum.rs` | F3, F4 | quantum progress along a route (row 179); the 27-cell neighbourhood stays deferred | Green Glade → Hurston arrival reproducible to the tick; the arrival crossing evented once; no per-cell work in transit. *WP-F6 PR 2:* the witness is the route bundle's (`uc-bot --quantum-route` on the prepared `phase1_route` record, Windows and Linux): the ship in the bundle's Hurston frame on the arrival tick, both epochs advanced exactly once, its position the oracle's within the bound, the arrival tick and state hash equal on both targets and equal to the oracle's (departure 391, arrival 1,548), exactly one `QT_ARRIVED` |
| **F7** Pad spawn, departure, approach, touchdown, C2 clearance | The Golem spawned on a Green Glade pad under the Pad grant; departure; approach clear of the coarse elevation map; touchdown in an authored Lorville landing area on the gear support points (`docs/pu/simulation-pack.md`). The C2's swept approach, door, gear and elevator clearance in the large station hangar and the Lorville XL top hangar | `crates/uc-rules/src/landing.rs`; the contact gate (`uc-conformance/src/gate.rs`) extended | F3, F4, F5; F10 (the clearance content) | Contact-gate tolerances kept | `scripts/contact_gate.ps1`: zero disagreements, **with route coverage named**: the queries that cover the Green Glade departure pad and the selected Lorville landing area are listed and counted as covered (the comparison leaves uncovered queries out, `docs/pu/simulation-pack.md`, `viewer/verification/WP-N6.md`, so zero disagreements alone proves nothing about them). End-to-end rule outcomes on the route: the Pad grant acquired before spawn and touchdown and released after; the approach corridor's clearance margin over the elevation map recorded; the gear-support decision on the selected pad. The C2: swept clearance through approach, door, gear and elevator in both hangars, reported per obstacle with its margin |
| **F8** Rust capsule motor | Walking aboard moves from CharacterMovement to a frame-local Rust capsule; walking samples carry velocity (WP-N4's recommendation, `viewer/verification/WP-N4.md`) | `crates/uc-rules/src/walk/` (`contact.rs` capsule); Unreal: first person, lifts, ladders, seats, the grant subsystem (WP-F8 brief) | F1; **F6** for Part A (PRs 1–2: F6's pack section kinds, ABI v3.3, registry encoding 4 and frozen corpus witnesses, which F8's numbering and projections build on); **F9** for Part B (PR 3's registrar integration uses F9's incarnation-keyed seats, with a test catalog until F9 merges; PR 4 needs F9 merged) | walking samples (deferred to Phase 1): rate re-set; registrar retention bounded (`ucsim/src/registrar.rs` keeps every admission) | Lift, ladder, door and seat automation green; ship → hangar frame switch with zero stale-epoch applications; observer within 50 mm; registrar memory bounded over an hour |
| **F9** Presentation and input | Flight and quantum input become commands; publications drive the ship, thruster effects (WP-M4) and the HUD; Unreal's origin follows the player's frame; nothing flows back into simulation state (§3). The game's session loads the scenario bundle (F10 writes it), and placed ships (prepared, Garage, ad hoc) get their identity by `Create` under a requested id, with registrar resources keyed on the incarnation (WP-N5's open item; requirements in the F1 brief §6) | `game/Source/UnrealCitizen/Private/Flight/` (new), the sim subsystem and tick hooks, ship placement and `SCGrants` identity; from F9 PR 1 also `crates/ucsim` (registrar, session, the strict open, slots), `uc-rules/src/grants.rs` (handles, ship kinds, exact rows, strict attachments, retirement, detach, the switch) and `game/…/Private/Sim/` (one session, session epochs, placement tokens, the ledger, the lane queue), `SCBridge` (per-resource arbiter, strict door and lift paths); the command log and `/sim/record` in F9 PR 2; Part B depends on WP-F7 Part A and WP-F8 PR 2 | F1 (ABI), F10 (the bundle), then F4–F7 | 60 Hz tick: the flight-feel check its adoption is conditional on (§4) | The trip flyable in PIE; game-thread bridge cost ≤ 1 ms p99; frame time recorded against the N4 control; **flight feel at 60 Hz** assessed by the owner on the Golem and the Gladius (hover, slow docking, boost, a hard turn), with the 60 Hz disposition updated in §4; ship identity: a real-pack Golem placed with an identity and its seat claimed through the registrar, a failed placement, a denied destroy and its retry, a lost receipt (an `APPLIED`, and a `DENIED` for a requested id already live), and re-creation while a seat and a door are held with delayed old-incarnation operations (F1 brief §6) |
| **F10** Scenario and content | A scenario across environments: the Green Glade exterior, a Lorville top hangar, a Hurston surface mesh from the elevation map (today every scenario has one environment). For F7's clearance test, the C2 in the large station hangar (`Hangar_LargeFront_RestStop`, N3 M5/M6) and in the Lorville XL top hangar (`Hangar_XLTop_Lorville`), prepared with their packs; the existing `c2_hangar` scenario uses a high-tech XL hangar, not these | `game/Config/Scenarios/`, the scenario subsystem, the prep commandlet's level and prepared-record steps (not its simulation-pack step, which F2 owns) | F2's schema, N3, N7 | — | Prep writes every level and pack; their digests recorded in the scenario's prepared record |
| **F11** Phase 1 gate | The scripted trip end to end in the corpus, in `uc-bot` on Windows and Linux, and in the game through `/sim` routes and an RPC driver | `scripts/check_determinism.ps1`, `scripts/build_linux.ps1` (its crate list grows), `game/scripts/rpc/`, `viewer/verification/WP-F11.md` | all | — | **The Phase 1 gate**: station → quantum → land → walk out; equal hashes and receipts on both targets; F2's gating rows passing on the reference model and its provisional rows reported (decision 4) |

## Order

- **Wave 1:** F1 and F2 in parallel (F1 owns the ABI, `uc-rules` and `ucsim`; F2 owns the pack format, the writer and
  the prep's simulation-pack step). F2 lands its schema and writer change first, as its own PR. F11's runner skeleton
  and the Linux crate list start here.
- **Wave 1b:** F3 and F10 once F2's schema has landed: F3 adds the world section on it, F10 the levels and prepared
  records; neither edits the pack format or the simulation-pack step.
- **Wave 2:** F4 (F1, F2) and F5 (F1, F2, F3) in parallel, each in its own `uc-rules` module and corpus files
  (F1 lands the dispatch skeleton). F4's first PR lands the flight-model seam and the environment-sample type before
  F5 integrates: F5 owns `environment.rs` and the reference model's aerodynamics in their own file under
  `uc-rules/src/flight/` (including the aero-surface rotation order that F2 left to it), and touches the seam only
  through that type. F9 starts once F1's ABI exists.
- **Wave 3:** F6 (F3, F4) and F7 (F3, F4, F5, F10); **F8 Part A** (PRs 1–2) once F6 has merged (its pack kinds, ABI and
  frozen witnesses), in its own `uc-rules/src/walk/` module and corpus files.
- **Wave 4:** F8 PR 3 alongside F9 (its registrar integration on F9's incarnation-keyed seats; a test catalog of the
  same shape until F9 merges) and **F8 PR 4 after F9 has merged** (the game's session content, placed-ship identity,
  seat and flight-control keys).
- **Last:** F11 runs the gate.

The parallel packages share the cargo lock (at most two builds at a time, `AGENTS.md`, "Building"); UE builds are the second lock.

## Flight-model seam (D21)

Phase 1 flies a **reference model** built from Star Citizen's flight records (F2's flight section). It exists to
verify the networking core and the rules. A later package replaces it with our own atmospheric model (below). F4's
first PR specifies and lands the seam; these are its requirements.

**What the seam bounds.** Replacing the model changes:
- the model's module, its pack section and its prep extractor;
- the flight-dependent witnesses (below);
- the new rules and content the replacement brings: runways and magnetic slings, a changed route, its own acceptance.

The core, the ABI, the publication and contact contracts, and the rules and presentation code that consume flight
outcomes do not change.

**Interface.** Flight rules live in `uc-rules/src/flight/`, behind one interface; the reference model is its first
implementation. How it dispatches is F4's choice, under §3's determinism contract.
- **Units and frames.** One call per ship per 60 Hz tick. Demand is in the ship's frame; state and motion are in the
  ship's current parent frame.
- **Inputs:**
  - the ship's state: pose, and linear and angular velocity;
  - the model's own state (below);
  - the pilot's demand under the `FlightControl` fence;
  - an environment sample: gravity, and the atmosphere's state (inside or outside, density, and wind if one is
    declared);
  - the model's pack data, read-only.
- **Output:**
  - a **proposed** motion for the tick: new linear and angular velocity, from propulsion, aerodynamics and gravity;
  - the model's next state;
  - an **actuation summary** (below).
  The model never resolves contact and never moves the pose itself.
- **Tick order**, owned by the rules dispatch (F1's skeleton) and the same for every model:
  1. the environment sample at the pose the tick starts from;
  2. the model step;
  3. the shared integrator moves the pose, quantized on the lattice;
  4. swept contact against the simulation pack resolves the proposed sweep (F4's swept contact, F7's landing);
  5. frame transitions are committed.
- **Model state.** Whatever a model keeps between ticks (controller integrators, actuator ramps, its own load-dependent
  mass and inertia) is part of the ship's canonical state. It is tagged with the model's identity, encoded by the
  model's codec, included in the state hash and carried by checkpoint and restore. The reference model may keep none;
  the interface must still carry it.
- **Actuation summary.** Model-independent, published through the ABI. For each of the six linear and three angular
  axes it gives the demanded and the applied fraction, plus the mode (SCM, boost). F9's thruster effects and HUD read
  only this and the published motion, never model internals. Mapping an axis to the thruster ports that show it is
  presentation data, kept outside the model.
- **Capabilities.** Rules and brains outside the model (pad spawn, departure, approach and touchdown in F7; bot brains)
  query what a ship can do in a given environment, instead of assuming that every ship can hover. For example: can it
  hold its position in atmosphere at zero airspeed (VTOL), and what is its least flying speed there? Under the
  reference model every ship hovers. Under the replacement a ship without VTOL capability cannot, and it departs from
  a runway or a magnetic sling. The query is a pure rules function; Rust bots call it directly, and the ABI publishes
  its result per ship when the game needs it.
- **No other rule** reads flight parameters or computes flight forces.

**Aerodynamics belong to the model.** F5 supplies the environment; lift and drag are the model's. The reference model
takes them from the flight controller's `AerodynamicsParams`, the client's whole-ship law (WP-F5 §5, flight schema 2), not
from its aero surfaces, which flight schema 2 carries unused; the replacement derives them from shape and mass
distribution.

**Pack data.**
- *Amended by WP-F6 PR 1 (§3, §15):* the quantum drive moves to a kind of its own **now**, not when the reference
  model retires: kind 6 (`quantum`), schema 1, written by prep, carries every scalar leaf of the fitted drive the
  client's drive reads (kind 3 lacks the calibration fields). Kind 3's `quantum` block stays in the flight section,
  carried and **unread** by the rules, until a flight schema revision removes it; the two are checked equal.
- A replacement model adds a section kind of its own, written at prep. The pack container, the vehicle (contact)
  section and the other sections are unchanged (`docs/pu/simulation-pack.md`: versioning is per kind and schema).
- Packs, their digests and the prepared records were re-written with kind 6 (WP-F6 PR 1).
- **Required sections.** A digest identifies a pack; it does not say that the pack holds what a ruleset needs. So the
  ruleset declares the `(kind, schema)` pairs each entity kind requires (a ship: its vehicle section, its model's
  flight data and its quantum data). They are checked when a session is created and when an entity is created from
  content. A missing one is refused before play (`UC_INCOMPATIBLE` at creation, a denied `Create` after). F1 adds the
  check; F4 and F6 declare their pairs. The ship requirement `(quantum, 1)` is the **ruleset's**, beside the flight
  model's pairs, whatever the model (WP-F6 PR 1). A test refuses an older pack (kind 3 only) against a ruleset that
  requires a quantum kind (`uc-rules` `tests/quantum.rs`, `ucsim` `tests/pack.rs`). WP-F8 PR 1 adds `(interior, 1)` to
  every ship and to every environment (`Requirements::environment`), and a walker requires `(actor, 1)` (the walker
  kind came with WP-F8 PR 2, #107); an older bundle is refused (`uc-rules` `tests/interior.rs`, `ucsim` `tests/pack.rs`). WP-F7 PR 1
  adds `(landing, 1)` to every ship (the ruleset's, whatever the model); a pack of kinds 1, 3, 6 and 8 only is refused
  (`uc-rules` `tests/landing.rs`, `ucsim` `tests/pack.rs`).

**Identity.** The model and its version are part of the ruleset version (`RulesetId`). A session refuses a peer or a
checkpoint with another model or other content before play. Tests cover a mismatched model, mismatched content and a
restore from another model's checkpoint.

**Witnesses.** The corpus is split three ways:
- **model-independent fixtures:** registry, grants, contact, frames, with a scripted motion source instead of a flight
  model;
- **flight-dependent witnesses**, named per model;
- **end-to-end witnesses** (F11's trip), which include flight outcomes and whole-state hashes.

A new model re-baselines the second and third groups, with every changed baseline and receipt reviewed together with
the rule change (WP-N2). Baselines of a model stay while that model is supported.

**F4's exit test for the seam.**
- A deterministic synthetic substitute model with state of its own drives the same interfaces, through the same
  consumers, unchanged.
- It replays equally on both canonical targets and survives checkpoint and restore.
- Checks that need F5, F7 or F9 run at their exits, with the substitute model again.

**Acceptance per model.** F2's data-match reference applies to the reference model only (decision 4). The replacement
is accepted against its own design, not against Star Citizen's numbers.

## Later: our own atmospheric flight model (D21)

This package comes after Phase 1 and is not part of its gate. It starts with its own brief and owner decisions.

*Owner, 2026-12-01 (WP-F5 §10):* the reference model stays faithful to the client's data for now; our own flight model
is iterated independently once a harness exists that can be played for feel and evaluated for efficiency and options in
NPC fights; the intended direction is a **more restrictive model** (less rotating on the spot, no levitation without
VTOL) to make air combat, ground delivery and air support more strategic; the seam stays where it is, so the later
model replaces the reference model without touching the rules. Its ship data is already in the format: flight schema 2
(WP-F5 §5.2) carries every field the client's flight model reads from the ship records, the ones the reference model
does not use extracted, validated and carried unused, so the later model needs no format change for them.

Its brief decides:
- which archive data gives each ship's shape and mass distribution (hull meshes, part masses), and what is declared;
- how VTOL capability is decided: from data, or declared per ship;
- runways and magnetic slings as world content and as rules;
- the atmospheric roster, and the route's atmospheric leg if the Golem leaves it.

## Owner decisions (with recommendations)

1. **Start condition.** *Decided 2026-11-30:* the owner asked for the Shipping package of `c2_hangar`; its Lifetime
   half passed the same day.
2. **Declared models where the data is silent** (quantum braking and stage transitions, atmospheric density against
   altitude, the gravity decay law; N3 §4, `planet-data.md`). *Recommendation:* allow them, labelled as declared in the
   register with their source, as N7 did for the surface. *Decided 2026-11-30 (owner, as recommended).*
3. **Flight model.** An IFCS-envelope controller (the data gives speed, acceleration and angular limits) or rigid-body
   torque (needs a centre of mass and inertia the data does not have; N3 §4). *Recommendation:* the envelope controller.
   *Owner, 2026-11-30 (D21):* the flight model must be replaceable by our own atmospheric model. *Working
   interpretation, reversible by the owner:* the envelope controller becomes Phase 1's **reference model**, behind
   the seam above. The replacement brings the shape and mass distribution that rigid-body torque needs.
4. **What "data-matched" means.** Values derived from DataCore records, or measured in the live game.
   *Recommendation:* DataCore-derived for the gate, with the reference fixed independently of the model before F4 runs:
   F2's brief states each ship's mode, load, the fields used, the derivation and the tolerance, and the owner approves
   it, so a model and a reference cannot agree by sharing an assumption. An in-game capture (the owner's
   reference-capture route) is what promotes a provisional row (an assumption with no source record) to gating, when
   it confirms that assumption (one that disagrees keeps the row provisional and revises the reference, F2 §3), and
   a further check if the model and the game disagree in feel. Note that `linearMaxAcceleration` reads 400
   for all three ships while the C2's thrust over mass gives 68 m/s² (N3 §1), and N3 leaves the active profile open:
   the brief needs one declared rule for which value is the reference.
   *Owner, 2026-11-30:* WP-F2's reference (its §3) is approved **as provisional**; game data may verify the networking
   core and the rules, and our own model will replace the flight model (D21). *Working interpretation, reversible by
   the owner:*
   - The reference verifies the rules on the reference model; it is not a fidelity target.
   - R1–R3 (top speeds) and R7 (the angular acceleration limit) gate F4 and the Phase 1 gate, because no unsourced
     assumption enters them. R1–R3 read scalar record fields. R7's three components are equal for each ship (400, N3
     §1), so the unsourced angular axis mapping cannot change it; a ship whose components differ would have a
     provisional R7. These rows test that the rules do what the records say.
   - R4–R6 (angular rates, linear accelerations) are reported, not gating.
   - No in-game capture is planned to promote them; the replacement gets its own acceptance.
5. **Departure and arrival places.** Green Glade's exterior pad (N3 M5) or an instanced hangar; which Lorville top
   hangar. *Recommendation:* the exterior pad (its pose is already matched) and a Lorville top hangar whose instance N3
   traced to its base landing area (M6); its placement in the city and on the body is F3's to establish.
   *Decided 2026-11-30 (owner, as recommended).*
6. **Scope cuts.** Hurston shown as the coarse mesh plus the hangar (no Lorville city geometry); quantum fuel left out
   (its conversion is unresolved, N3 §2); the Gladius in the data-match tests and the flight-feel assessment (F9),
   the C2 in the data-match and clearance tests (F7); neither flies the trip. *Recommendation:* all three.
   *Decided 2026-11-30 (owner, all three as recommended).*

**Still open in the data, not answered by it.** N3 and N7 leave these unresolved: the active controller and thrust
profile, physical thrust axes (mount flags give no thrust vectors), the unit and epoch of Hurston's rotation, the
atmospheric pressure unit, gravity outside Green Glade, the Lorville quantum marker and arrival geometry, and the full
Lorville hangar → city → body placement chain (`docs/pu/data-inventory.md` §4, M6; `docs/pu/planet-data.md`). F2 and F3
investigate them; whatever stays unknown becomes a declared model under decision 2 or an owner question, never a
silent game value.

**Resolved since** (the register, `docs/04-persistent-universe.md` §4, rows "Hurston rotation" to "Interior placement
links" and "Spin epoch"): the rotation's unit is sourced (hours per revolution) and its epoch declared (WP-F3 §5.1,
WP-F5 §2.2); the pressure unit is sourced (atmospheres; WP-F3 §5.2, WP-F5 §4.2); gravity outside grids is declared
(WP-F3 §5.3, amended by WP-F5 §3.1's grid rule); the Lorville quantum marker is declared (the city container's pivot,
WP-F3 §5.4); the placement chain is sourced, with a declared identity join (WP-F3 §4). **Still open:** the active
controller and thrust profile and the physical thrust axes, the arrival
geometry at Lorville (WP-F6 §16, an owner choice), and the pinned gateways with that join (WP-F7 §22, owner
question 2).

## Risks

- **The ABI change touches everything.** It is one-dimensional today, so every consumer and every corpus hash changes
  in F1; WP-N2 requires hashes reviewed together with the rule change.
- **"Data-matched" is partly a modelling claim** (decision 4): inertia, the active profile and quantum braking are open.
  Under D21 it matters less: the match verifies the rules on the reference model, not the flight we will ship.
- **The route ship may not fly our own atmospheric model** (D21). Phase 1 is unaffected, because the reference model
  hovers. The atmospheric leg is revisited when the replacement starts.
- **Approach clearance is coarse.** Elevation texels are about 5 × 3 km with 146–219 m RMS residuals (N7); with no
  metre-scale ground (§8) the corridor needs a wide margin, and touchdown relies on the authored landing area.
- **Presentation cost.** Moving the exterior cost +20–22 % p99 frame time over terrain (§2.2); collidable exterior
  content about 4.7 µs per body.
- **Floating-point in the rules.** `contact.rs` already uses f64 with libm; orientation, drag and gravity add
  transcendental maths under §3's no-FMA contract, checked by the determinism script.
- **Unbounded registrar retention** (F8): the N1 gate run already held 6,376–7,237 requests.
- **Disk.** Tight (`AGENTS.md` "Building" has the current figure); a multi-environment scenario adds prepared levels.
