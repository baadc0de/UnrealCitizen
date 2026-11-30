# WP-F4 — 6-DOF flight rules: the seam and the reference model

Phase 1, wave 2 (`docs/work-packages/WP-F0-phase1-plan.md`, F4 row and "Flight-model seam"). F1 gave the registry, exact
positions and the tick dispatch skeleton; F2 gave each ship's typed flight section. F4 lands:
- the **flight-model seam**, the one interface every flight model implements (D21);
- the **reference model** behind it, an envelope controller driven by the game's records;
- orientation and angular motion in canonical state;
- the pilot's demand as a latched command;
- the actuation summary and the capability query;
- swept fast-approach contact.

The reference model verifies the networking core and the rules. It is not a fidelity target; our own atmospheric
model replaces it later (D21).

## Deliverables, in order

1. **PR 1: the seam and the reference model.**
   - The interface, the model state and the tick order.
   - Orientation and angular velocity.
   - The finer velocity lattice (§2).
   - The demand command.
   - The reference model, the actuation summary in the ABI, and the capability query.
   - A stateful substitute model through the same interfaces.
   - The data-match tests (R1–R3, R7 gating; R4–R6 reported) and the docking creep test.
2. **PR 2: swept contact.** Stage 5 of the tick against environment content placed in content frames, so a fast
   approach cannot pass through a hull or a pad.

## 1. The seam (`uc-rules/src/flight/`)

**One trait.** `FlightModel` is implemented once per model. The rules are generic over it (`Rules<M>`, `World<M>`).
Production is `Rules<Reference>`; tests instantiate others. Generic dispatch adds no per-entity indirection, and the
model is chosen when the binary is built, as the ruleset is.

```text
trait FlightModel {
    const TAG: u32;                         // the model's identity; part of RulesetId (below)
    type Params;                            // decoded once per vehicle asset from the model's own pack section
    type State: canonical codec, ≤ 4096 B   // what it keeps between ticks
    fn required() -> &[(SectionKind, schema)]
    fn params(content, vehicle ordinal) -> Result<Params>
    fn initial(&Params) -> State
    fn step(&Params, &State, &Kinematics, &Demand, &Environment) -> Step { velocity, angular, state, actuation }
    fn capabilities(&Params, &Environment) -> Capabilities
}
```

**Units and frames.**
- One call per ship per 60 Hz tick.
- `Kinematics` gives the ship's velocity in its parent frame (µm/s, §2), its orientation (a unit quaternion, §2) and
  its angular velocity in its own body frame (µdeg/s). `Demand` is in the body frame.
- The step returns the new linear velocity in the parent frame and the new body angular velocity.
- The model never moves the pose and never resolves contact (seam rule).

**Tick order.** F1's skeleton is filled without reordering:
1. commands;
2. environment sample;
3. model step;
4. the shared integrator moves position and orientation;
5. contact (PR 2);
6. rule-generated frame transitions (F7, F8).

**Environment sample.**
- The type `Environment` lands here: gravity in the parent frame (µm/s²), and the atmosphere as a flag, density and
  wind.
- F4 fills it with zeros and "outside". F5 fills it from the world, touching the seam only through this type.

**Model state.** It lives in F1's slot on each ship, tagged with `M::TAG`, encoded by `M::State`'s codec, hashed and
checkpointed. A restore whose tag differs from the build's model is refused. The reference model keeps nothing (an
empty state); the substitute keeps something (§5).

**Identity.** `RulesetId.version` stays the rules version. The rules digest already covers the model's source, and F4
adds `M::TAG` to the digest's input and to the checkpoint header. A peer or checkpoint built with another model is
therefore refused before play. Tests cover a checkpoint from another model.

**Required sections.** `M::required()` joins F1's per-kind requirements: the reference model requires `flight` schema
1. It is checked at session creation for every asset and at `Create`. An older pack without the section is refused.

**Capabilities.** `capabilities(params, environment)` gives:
- `hover`: whether the ship can hold position at zero airspeed in that environment;
- `min_flying_speed_mm_s`.

The reference model answers `hover = true` and `0` everywhere. Rules outside the model (F7) and bot brains call it.
The ABI publishes it when F9 needs it (an extension then, not now).

**Actuation summary.** For each ship, per tick:
- for each of 6 linear directions (±X, ±Y, ±Z) and 3 angular axes: the demanded fraction and the applied fraction, in
  parts per million;
- the mode.

It is model-independent. It is published through the ABI as an optional array, `UcActuation` (v3.2 of `UcBuffers`
and `UcPublication`, capability `UC_CAP_ACTUATION`, under F1's extension rule). F9's thruster effects and HUD read only
this and the published motion.

## 2. Canonical motion

**Velocity lattice: 1 µm/s (a register change).**
- At 1 mm/s, a ship creeping at 1 mm/s along its own axis while yawed 30° has a parent-frame velocity of
  (0.866, 0.5) mm/s. That quantizes to (1, 1) or (1, 0), and the error grows by up to 0.5 mm every second. The
  creep test (10 minutes, within one quantum of exact travel) cannot pass.
- At 1 µm/s the rounding error is at most 0.5 µm/s, under 0.3 mm in 10 minutes.
- Velocity becomes `i64` µm/s (±9.2 × 10⁹ m/s, ample for quantum cruise at 2.2 × 10⁸ mm/s). Exact position becomes an
  `i128` in sixtieths of a micrometre, so a tick still moves a position by exactly its velocity.
- **ABI (unchanged layout).** `pos_mm` and `sub_mm` keep their meaning: the floor millimetre, then sixtieths of a
  millimetre, floored from the finer position. `vel_mm_s` is rounded half away from zero. The finer values are in the
  optional `UcMotion` array (v3.2): `sub_um` and `vel_um_s`.
- F1's `UC_THRUST` keeps its mm/s payload for bodies, multiplied by 1,000.
- The §4 register row "velocity lattice 1 mm/s, adopt; condition: the flight package tests slow creep" is re-registered
  with this evidence.

**Orientation.**
- A unit quaternion in the ship's parent frame, four `i32` components scaled by 2³⁰. That is a resolution of about
  1 × 10⁻⁹, or about 2 × 10⁻⁹ rad in angle.
- **Canonical form:** `w ≥ 0`, renormalized every tick. Normalization and rounding are in `f64` with `libm`, under
  §3's no-FMA contract; the rounding is half away from zero.
- Published in `UcEntityView.orientation` and `UcFrame.orientation`, the fields F1 reserved, as (x, y, z, w).

**Angular velocity.**
- Body rates about X (roll), Y (pitch) and Z (yaw), in µdeg/s (`i64`), the flight section's unit. Published in
  `UcEntityView.angular_velocity`.
- `q_ω` = 1 µdeg/s. This fills the §4 row "orientation and angular-rate quanta".

**The shared integrator** (stage 4):
- position: `s += v` (sixtieths of a µm, exact);
- orientation: `q' = normalize(q ⊗ exp(½ ω Δt))`, with Δt = 1/60 s, computed in `f64` with `libm` from the quantized
  values and quantized again.

**Frame changes with rotation.**
- F1's exact reframe adds rotation: a ship frame's orientation is its ship's quaternion, and content frames are
  identity until F3 gives them one.
- A reframe rotates the position and the velocity through the chain. Those are not exact: they are rounded once, half
  away from zero, on the µm lattice.
- The orientation is composed through the chain and quantized.
- Rounding happens only at a frame change, never per tick. The corpus's hand-computed reframe cases gain rotated
  frames, with their expected rounding.

**Ship orientation at create.** `UC_CREATE` gets an orientation in the payload (four `i32`, using 16 of the 32 free
bytes); zero means identity.

## 3. Demand (`UC_DEMAND`)

**Payload** (fits the 96 bytes):
- `linear[3]` and `angular[3]`: `i32` in ppm, −1,000,000 to 1,000,000;
- `mode` (`u32`: SCM 0, boost 1, maximum 2);
- `flight_epoch` (`u64`);
- every other byte zero.

**Latched.** The demand is stored on the ship (canonical state, model-independent), so the last applicable demand
wins by log order (F1 §2). A ship with no demand holds zero.

**Subject and lane.** The subject is the ship (its fence: generation, frame, membership). The lane is the ship's id.

**The flight-control fence** (`uc-rules/src/grants.rs`).
- The registrar that holds `FlightControl` leases is outside the session's canonical state in Phase 1. Its test
  transport is replaced by `persistd` in Phase 2.
- So the canonical rules record `flight_epoch` with the demand. When a session is bound to a registrar, the host
  refuses a demand whose epoch is not the actor's current `FlightControl` epoch for that ship, as a terminal `STALE`
  decided before the rules (as live thrust expiry is).
- An unbound (offline or toy) session takes epoch 0 only.
- Phase 2 moves the check into canonical rules with the grants. Recorded as an open item.

## 4. The reference model

An envelope controller from the flight section (F2), with the F2 brief's frame and axis conventions. All maths is per
tick, in the body frame, then rotated into the parent frame.

**Target velocity.**
- Each axis's demand times its limit: `demand × limit`. The limits:
  - **SCM:** `scm_speed` on every axis, and the magnitude capped at `scm_speed`;
  - **boost:** `boost_forward` on +X, `boost_backward` on −X, `scm_speed` × the afterburner speed multiplier on Y and
    Z;
  - **maximum:** the magnitude capped at `max_speed`, with demand along +X reaching `max_speed`.
- R1–R3 test these limits along ±X.

**Linear acceleration limit**, per body direction.
- In SCM: `min(Σ capacity of the ports assigned to that direction ÷ mass, linear_max_accel)`. The port assignment and
  the mass are F2 §3's declared rules (R5).
- In boost: × the sign-matched afterburner multiplier (R6).
- The controller moves each body axis toward its target by at most that limit × Δt, using the limit of the direction
  it accelerates in.
- Gravity from the environment is compensated within the same limits: hover is possible while thrust allows
  (capability `hover`).

**Angular.**
- The target rate is `demand × max_angular` (R4: the SCM set), × the afterburner angular multiplier in boost.
- Each axis moves toward its target by at most `rotation_max_accel × Δt` (R7).

**State and summary.** No model state. Aerodynamics are zero in F4; F5 adds them in their own file behind the seam.
The actuation summary reports the demand and the applied fraction of each limit.

**Parameters.**
- Decoded once per vehicle asset at session creation into integer limits: µm/s, µm/s² and µdeg/s².
- The conversions from the flight section's storage units are exact.
- The thrust-to-mass division rounds half away from zero to µm/s². This is the one rounding.
- No constant comes from code: every limit is a record field or F2 §3's declared rule, cited in the module header.

## 5. Tests and exit check (PR 1)

**Data match** (F2 §3, procedure and tolerances unchanged except the lattice).
- For the Golem, C2 and Gladius, with their real flight sections, measured through the session:
  - **gating:** R1 (SCM +X top speed), R2 (boost ±X), R3 (maximum) and R7 (angular acceleration limit, one-tick window);
  - **reported:** R4 (angular rates), R5 (SCM linear accelerations), R6 (boost).
- The packs are game-derived and not committed, so this is an ignored test run at prep (as F2's archive test). CI runs
  the same procedure on a synthetic flight section committed with `uc-pack`'s fixtures.

**Docking creep.**
- 1, 7 and 30 mm/s demands per axis, with the ship yawed 30° and rolled 45°, and slow reversals every 20 s, for 10
  minutes.
- The position stays within one millimetre of the exact travel and never stalls.

**Seam.**
- A substitute model (`uc-conformance`) with state of its own: a damped integrator whose state carries its last
  error. It drives the same world, commands, publications, checkpoint and corpus.
- It replays equally on Windows and Arch (its witnesses join `uc-bot`'s output) and survives restore at every boundary.
- A checkpoint from the reference model is refused under the substitute, and the reverse.
- A pack without a `flight` section is refused under the reference model.

**Corpus.**
- New cases:
  - flight: demand, mode changes, a turn and a reframe of a rotating ship;
  - rotated reframes;
  - creep (short form).
- Flight-dependent witnesses are named per model (F0 seam, witnesses). The model-independent F1 cases keep their
  scripted motion.
- `scripts/check_determinism.ps1` is equal on both targets.

**ABI.**
- `UC_DEMAND`.
- The v3.2 arrays `UcActuation` and `UcMotion`, tested like F1's tombstones: an old caller, a new caller, mixed
  coverage.
- The orientation and angular velocity fields are filled.
- The game builds; its corpus run equals `uc-bot`.

**Cost.**
- µs per entity-tick with 1,000 flying ships, Windows and Arch, against §2.4's 3 µs at p99. Recorded; a miss is
  reported and investigated before PR 2.

## 6. Swept contact (PR 2)

- **Content.** A content frame may carry an environment section (its id). F3 fills these for the world; tests give them
  directly, using the synthetic platform fixture.
- **Stage 5.**
  - The ship's hull box (`contact::hull_box` of its vehicle section), oriented, is swept from its pose at the start of
    the tick to the integrator's result, against every environment in its frame and the frame's parent.
  - On a hit: the position stops at first contact less the gate's 2 mm, and the velocity component into the surface's
    normal becomes zero.
  - The result is exact on the lattice and identical on both targets (`contact.rs` is already canonical).
- **Tests.** A Gladius-class approach at maximum speed (19.9 m per tick) into a pad does not tunnel. A grazing pass
  keeps its tangential speed. Contact gate figures unchanged.

## Register (§4)

- **Velocity lattice:** 1 µm/s, replacing 1 mm/s, with the creep evidence. Exact position in sixtieths of a
  micrometre.
- **Orientation:** a unit quaternion in `i32` units of 2⁻³⁰ with `w ≥ 0`.
- **Angular rate:** 1 µdeg/s.
- **Frame-change rounding:** once per reframe, on the µm lattice.
- **Reference-model parameters:** each one cited to a record field or to F2 §3's declared rules; no code constants.

## Not in F4

- Gravity, atmosphere and aerodynamics (F5).
- Quantum travel (F6).
- Landing rules (F7).
- Input and presentation (F9).
- The flight-control fence in canonical rules (Phase 2).
- Our own atmospheric model (after Phase 1, D21).
