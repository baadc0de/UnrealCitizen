# WP-F4 — 6-DOF flight rules: the seam and the reference model

Phase 1, wave 2 (`docs/work-packages/WP-F0-phase1-plan.md`, F4 row and "Flight-model seam"). F1 gave the registry, exact
positions and the tick dispatch skeleton; F2 gave each ship's typed flight section. F4 lands:
- the **flight-model seam**, the one interface every flight model implements (D21);
- the **reference model** behind it, an envelope controller driven by the game's records;
- orientation and angular motion, an exact motion lattice and rotating frames;
- canonical pilot authority and the pilot's demand;
- the actuation summary and the capability query;
- swept fast-approach contact.

The reference model verifies the networking core and the rules. It is not a fidelity target; our own atmospheric
model replaces it later (D21). R1–R3 and R7 check that the reference implementation reproduces record-derived limits.
They do not establish live-game fidelity.

Design review: Terra r1 (`out/review/f4-brief-terra.md`, 9 findings), answered below.

## Deliverables, in order

1. **PR 1: the seam and the reference model.** Sections 1–5: motion lattice, orientation, rotating frames, pilot and
   demand, the reference model, ABI v3.2, the substitute model, the data-match, creep and determinism tests.
2. **PR 2: swept contact** (§6). Its design detail is reviewed again before it starts, against what PR 1 built.

## 1. The seam (`uc-rules/src/flight/`)

**One trait.** `FlightModel` is implemented once per model. The rules are generic over it (`Rules<M>`, `World<M>`):
- production is `Rules<Reference>`;
- the substitute model (§5), `Rules<Substitute>`, lives in `uc-rules` beside it, so its source is in the rules digest.
  Production never instantiates it.

Generic dispatch adds no per-entity indirection.

```text
trait FlightModel {
    const TAG: u32;                          // model identity, version included; part of the rules identity
    type Params;                             // decoded once per vehicle asset from the model's own pack section
    type State: canonical codec, ≤ 4096 B    // what it keeps between ticks
    fn required() -> &[(SectionKind, schema)]
    fn params(content, vehicle ordinal) -> Result<Params>
    fn initial(&Params) -> State
    fn step(&Params, &State, &Kinematics, &Control, &Environment) -> Step { dv_body, dw_body, state, actuation }
    fn capabilities(&Params, &State, &Kinematics, &Environment) -> Capabilities
}
```

**Units and frames.** All are integers on the lattice of §2.
- One call per ship per tick, from the state the tick's stage 1 left (the snapshot of §2).
- `Kinematics`: the ship's pose in its parent frame (exact position, orientation), its velocity in the parent frame
  and its body angular velocity.
- `Control`: the latched demand (§3). It is in the body frame and expressed in the model's terms.
- `Environment`, in the parent frame: gravity (µm/s²), whether inside the atmosphere, air density (mg/m³), and wind
  velocity (lattice velocity units).
- **The step returns a change of velocity in the body frame** (`dv_body`, `dw_body`), never a pose. The shared
  integrator rotates `dv_body` into the parent frame and applies both. The model never moves the pose and never
  resolves contact.

**Tick order**, F1's skeleton filled without reordering:
1. commands;
2. environment sample;
3. model step;
4. the shared integrator moves velocity, position and orientation;
5. contact (PR 2);
6. rule-generated frame transitions (F7, F8).

**Model state.** It lives in F1's slot on each ship, tagged with `M::TAG`, encoded by `M::State`'s codec, hashed and
checkpointed. A restore whose tag differs from the build's model is refused. The reference model keeps nothing; the
substitute keeps something.

**Identity.** `RulesetId.version` stays the rules version. The rules digest covers both models' sources (they are in
`uc-rules`), and F4 adds `M::TAG` to the digest's input and to the checkpoint header. A peer or checkpoint built with
another model is refused before play. Tests cover a checkpoint from another model and content without the model's
section.

**Required sections.** `M::required()` joins F1's per-kind requirements; the reference model requires `flight` schema 1.
Checked at session creation for every asset and at `Create`.

**Capabilities**, given the model's state, the ship's pose and the environment:
- `hover`: whether the ship can hold position at zero airspeed.
- `min_flying_speed`, in µm/s.

For the reference model, `hover` is true when its largest directional acceleration limit, over the six body directions,
is at least the gravity magnitude (the ship may turn to use it), and `min_flying_speed` is zero. With F4's zero gravity
every ship hovers, as F0's seam states. With F5's gravity the answer comes from the thrust records.

**Actuation summary** (model-independent, §4 for the reference model's numbers). For each ship and tick:
- the mode;
- for the 3 linear and 3 angular body axes: the demanded fraction (signed ppm of the axis limit in that direction) and
  the applied fraction (signed ppm of the direction's acceleration limit actually used, gravity compensation
  included, saturated at ±1,000,000).

It is published through the ABI (§2). F9's effects and HUD read only it and the published motion.

**Consumers.** The capability query and the actuation summary have consumers in F4: the publication, and a rules-level
`flight::query` that F7 and bot brains will call. The substitute model is exercised through both, unchanged. F5, F7 and
F9 repeat their exits with the substitute model (F0 seam).

## 2. Canonical motion

### The lattice: exact under integer acceleration (register change)

| Quantity | Unit | Width | Range |
|---|---|---|---|
| Acceleration | 1 µm/s² | `i64` | |
| Velocity | 1/60 µm/s (the *v-unit*) | `i64` | ±1.5 × 10¹¹ m/s; quantum cruise is 2.2 × 10⁸ m/s |
| Position | 1/3,600 µm (the *s-unit*) | `i128` | the published millimetre still spans `i64` |

- A tick adds an acceleration `a` µm/s² to a velocity as exactly `a` v-units (a × 1/60 s).
- It adds a velocity `v` v-units to a position as exactly `v` s-units.
- Integration is therefore exact on any integer acceleration, and the only roundings are those listed below.
- F1's position in sixtieths of a millimetre becomes s-units (× 60,000).
- F1's velocity in mm/s becomes v-units (× 60,000). `UC_THRUST`'s mm/s payload is converted the same way.
- The register row "velocity lattice 1 mm/s" is re-registered. Its creep condition is what forced the change: at
  1 mm/s, a ship creeping at 1 mm/s while yawed 30° has a parent velocity that cannot be represented, and the error
  grows by up to 0.5 mm per second.

### Rounding points (all half away from zero, ties included; the complete list)

1. Thrust ÷ mass → µm/s², once per asset (parameters, §4).
2. Demand ppm × limit → v-units, once per command (§3).
3. A body-frame `dv` rotated into the parent frame (integer rotation, below), once per tick per ship.
4. Rotation of position, velocity and orientation at a rotated frame change, once per reframe.
5. Orientation integration and normalisation, once per tick per rotating ship.
6. The magnitude caps of §4: an integer square root (`isqrt`, floor) and a scaled division.

Nothing else rounds. In particular a steady velocity is never rotated and re-rounded (rule 3 applies to `dv` only), so
it cannot drift. All intermediate products are `i128` and checked. An overflow saturates the velocity at its range for
integration, or denies a reframe (F1's rule).

### Orientation

**Representation.** A quaternion `(x, y, z, w)` of `i32` components scaled by 2³⁰, the ship's orientation in its
parent frame.

**Canonical form:**
- `w > 0`; or `w = 0` and the first non-zero of `x, y, z` is positive.
- `|q|²` within 2⁶⁰ ± 2³⁴, which means unit length to about 1 × 10⁻⁸.

**Validation.** A `UC_CREATE` orientation of all zeros is the identity. Anything else is normalised and canonicalised,
or the create is denied when it is zero-length after the `i32` read. A restore with a non-canonical quaternion is
refused.

**Normalisation** (rounding point 5). Convert to `f64`, divide by the `libm` square root of the sum of squares, scale by
2³⁰, round, then canonicalise the sign. This is the only `f64` path on orientation. Its inputs are bounded unit-scale
values, never positions, and it follows §3's no-FMA contract.

**Integration** (stage 4).
- If the body angular velocity is zero, the orientation is untouched: a stationary pose never re-normalises.
- Otherwise `q' = normalise(q ⊗ (cos(θ/2), sin(θ/2) · ω̂))` with `θ = |ω| Δt`, computed in `f64` with `libm` from the
  quantized values.

**Angular velocity.** Body rates about X (roll), Y (pitch) and Z (yaw) relative to the parent frame, in µdeg/s (`i64`,
the flight section's unit); `q_ω` = 1 µdeg/s. A tick adds `dw_body`, an integer.

### Integer rotation

- A rotation matrix is derived from a canonical quaternion with integer formulas in `i128`, at scale 2⁶⁰, and rounded
  to scale 2³⁰.
- Rotating a vector multiplies in `i128` and divides by 2³⁰, rounding half away from zero.
- With positions below 2⁸⁰ s-units (±3.4 × 10¹¹ km), every product stays below 2¹¹¹.
- Inside a frame, no position ever goes through `f64`.

### Rotating frames, and the tick snapshot

**The snapshot.**
- **Stage 1 (commands).** Reframes read the state the previous command left, which is the previous tick's end state
  plus this tick's earlier commands (F1 §2).
- **Stages 2–4.** Each ship reads only its own state and its parent chain's state as at the end of stage 1, never a
  sibling's or parent's state after the sibling's own stage 4. Children are relative to their frame, so this order
  matters only for chain sampling. The executor keeps a stage-1 snapshot of every frame transform for stages 2–6, so
  the results do not depend on entity ids.
- Tests swap entity ids and compare.

**Frame chain.** A ship frame's transform in its parent is the ship's exact position `p_s`, orientation `R_s`, velocity
`v_s` and body angular velocity `ω_s` (rotated to the parent: `Ω_s = R_s ω_s`). Content frames are static (identity,
zero motion) until F3/F5 give them rotation.

**Child to parent**, for a point at `r`, velocity `u` and orientation `Q` in a ship frame:
- `r' = p_s + R_s r`
- `u' = v_s + R_s u + Ω_s × (R_s r)`
- `Q' = R_s Q`
- body angular velocity `ω'_body = ω_body + Q⁻¹ R_s⁻¹ Ω_s`

**Parent to child** is the exact inverse. A reframe composes these through the chain. It rounds once at the end for
each quantity (rounding point 4), with `i128` intermediates. Angular velocities convert from µdeg/s to rad for the
cross product: rounding point 4 covers that conversion and its inverse, in `f64` on bounded rates, never positions.

**Contact** changes no angular velocity (PR 2 may revisit).

**Tests.** Independently calculated nested cases, with non-zero offsets and rotation, in both crossing directions and
with swapped ids. A body leaving a rotating ship keeps its inertial velocity, `ω × r` included.

## 3. Pilot authority and demand

**Pilot (`UC_PILOT`).** Ships gain a canonical pilot: `(actor, flight_epoch)`, or vacant.
- `UC_PILOT` sets or clears it; its subject is the ship.
- When the session is bound to a registrar, the **host** submits it when the registrar grants, renews into a new epoch,
  releases, expires or hands off `FlightControl` for a ship of this session. It goes into the log like any command, so
  replay sees the same authority changes at the same ticks.
- An unbound session (offline, toy, corpus) submits it itself.
- Destroying or re-creating the ship clears it (a new incarnation has no pilot).

**Demand (`UC_DEMAND`).** Its subject is the ship.

| Payload field | Type | Meaning |
|---|---|---|
| `pilot` | `u64` | actor id |
| `flight_epoch` | `u64` | the pilot's epoch |
| `linear[3]` | `i32` | ppm of the axis limit in that direction; in **precision mode**, v-units directly |
| `angular[3]` | `i32` | ppm |
| `mode` | `u32` | SCM 0, boost 1, maximum 2, precision 3 |
| `hold_ticks` | `u32` | how long the demand holds, 1 to 600 |

- Every other byte is zero.
- Executed in log order, it is applied only when `(pilot, flight_epoch)` equals the ship's canonical pilot; otherwise
  it is a terminal `STALE`.
- An applied demand is latched with `expires = tick + hold_ticks`. At the start of stage 3, an expired or pilot-less
  demand is zero.
- So a released lease (via `UC_PILOT`), a disconnect (no refresh) and a handoff (a new pilot's epoch) each stop the old
  demand deterministically, within its hold.
- The game sends a demand every frame with a short hold (§4 of F9). Tests may hold up to 600 ticks, the lease TTL.

**Precision mode** carries the linear target directly in v-units, each axis clamped to the SCM limit. A docking demand
of 1 mm/s is then exactly 60,000 v-units, not a ppm of a 203 m/s limit.

**Tests.**
- Delayed demands across a pilot change.
- A lease lost without a replacement command (`UC_PILOT` clear).
- A handoff.
- A ship re-created under the same id.
- Expiry without refresh.
- Checkpoint and replay at each.

## 4. The reference model

An envelope controller from the flight section (F2), with F2 §3's frame, axis, port and profile rules. It keeps no
state.

**Parameters**, decoded once per asset into integers:
- speeds in v-units;
- accelerations in µm/s²;
- angular limits in µdeg/s and µdeg/s².

For each of the six body directions, the acceleration limit is `min(Σ thrustCapacity of the ports assigned to it ÷
mass, linear_max_accel)`. F2 §3 fixes the port precedence: `retro` → −X only, `main rear` → +X, otherwise each axis
flag. Boost multiplies by the direction's sign-matched afterburner multiplier (`accel_positive` for +, `accel_negative`
for −; `afterburner`, not `afterburner_new`). Every parameter is a record field or an F2 §3 declared rule, cited in the
module header; no code constants.

**Target velocity** (body frame, v-units), by mode:
- **SCM:** `t_i = demand_i × scm_speed`; if `|t| > scm_speed`, scale `t` to `scm_speed`.
- **Boost:**
  - +X `boost_forward`, −X `boost_backward`;
  - ±Y and ±Z `scm_speed × speed_positive / speed_negative` of their axis (the sign-matched afterburner speed
    multiplier);
  - each axis clamped to its own limit (a box, no magnitude cap). A declared rule: the records give no diagonal
    rule.
- **Maximum:** `t_i = demand_i × max_speed`; if `|t| > max_speed`, scale `t` to `max_speed`.
- **Precision:** `t_i = linear_i`, each clamped to ±`scm_speed`.
- The scaling multiplies by the cap and divides by `isqrt(|t|²)` (rounding point 6).

**Control law** (per tick, per body axis).
- **Error.** `e_i = t_i − u_i`, where `u` is the parent velocity rotated into the body frame (rounded; used only to
  decide, never stored).
- **Gravity.** The body-frame gravity `g_b` adds a per-tick change of `g_b,i` v-units: gravity in µm/s² is v-units per
  tick.
- **Change.** The controller asks for `dv_i = e_i − g_b,i`, clamped to `[−a⁻_i, +a⁺_i]` v-units per tick. These are the
  axis's direction limits in µm/s², which are v-units per tick.
- **Within one v-unit** of the target, `dv_i = −g_b,i` (hold), so a reached target produces no motion change.
- **The integrator** applies `R dv + g`. Gravity acts in the parent frame; the controller compensated it in the body
  frame.

**Angular control** (per body axis, µdeg/s).
- The target is `demand_i × max_angular_i` (R4; the SCM set), × `angular_velocity` multiplier in boost.
- The change is clamped to `± rotation_max_accel_i / 60` µdeg/s per tick. The division is exact when the record is a
  multiple of 60 µdeg/s², as all three ships' 400 °/s² is.
- A record that is not a multiple of 60 keeps the per-tick remainder in the model state. The reference model then
  becomes stateful for that ship.

**Aerodynamics:** zero in F4. F5 adds them in their own file behind the seam.

**Actuation summary:** the demanded fraction is the demand itself (ppm; precision mode scaled to the SCM limit); the
applied fraction is `dv_i / a_dir,i` in ppm.

## 5. Tests and exit check (PR 1)

**Data match** (F2 §3's procedure).
- **What runs.**
  - For the Golem, C2 and Gladius with their real flight sections, through the session's publications, against
    independently calculated expected values on every stated axis.
  - Game-derived packs are not committed, so this is an ignored test run at prep (as F2's archive test). CI runs the
    same procedure on a synthetic flight section committed with `uc-pack`'s fixtures.
- **Gating:** R1, R2 (±X), R3, and R7 (one-tick window).
- **Reported:** R4, R5, R6. A row that cannot be measured (a direction with no thrust, or a speed not reached within
  the stall bound) is reported as such, never passed.
- **Tolerances**, re-derived for the lattice and recorded in the brief before the first run:
  - speeds: 1 v-unit plus the f32 resolution 2⁻²³ × v;
  - accelerations: 2 v-units ÷ Δt plus 1 ppm;
  - R7: 2 q_ω ÷ Δt plus 1 ppm.
  - The 600-tick hold and the 3,600-tick stall bound are unchanged (the stall quantum is now 1 v-unit).

**Docking creep.**
- **The run.** Precision demands of 1, 7 and 30 mm/s per axis, ship yawed 30° and rolled 45°, reversals every 20 s,
  10 minutes, through the session.
- **Exact travel:** the integral of the controller's own expected velocity profile, computed independently in exact
  rational arithmetic from the accepted demands and the acceleration limits.
- **Acceptance:** the published position within one published quantum (1 mm) of exact travel, never stalled.
- The PR reports the error budget (rounding points 3 and 5) and the observed error separately.

**Determinism vectors** (both targets):
- ties at every rounding point;
- negative values;
- large coordinates (2⁷⁰ s-units);
- antipodal and half-turn quaternions;
- near-zero components;
- a ship stationary for 10 minutes (bit-identical pose);
- a rotating flight for 10 minutes;
- checkpoint and replay mid-flight.

**Seam.**
- **The substitute model:** a damped tracker whose state carries its last error and a counter. It runs the same world,
  commands, publications, capability query, actuation summary, checkpoint and corpus.
- It replays equally on Windows and Arch (its witnesses join `uc-bot`'s output) and survives restore at every boundary.
- Checkpoints cross-refused between the models; a pack without `flight` refused under the reference model.

**Corpus.**
- New cases: pilot and demand (all of §3), modes, a turn, rotating-frame reframes, a short creep.
- Flight-dependent witnesses are named per model (F0 seam). F1's model-independent cases keep their scripted motion.
- `scripts/check_determinism.ps1` is equal on both targets.

**ABI v3.2** (capability `UC_CAP_FLIGHT` covers all of it).
- New commands: `UC_PILOT` (19) and `UC_DEMAND` (20).
- `UC_CREATE` gains its orientation: `orientation[4]` (`int32_t`) at payload offset 64. An old library refuses a
  non-zero one, so callers check the capability.
- `UcEntityView.orientation` and `.angular_velocity` are filled.
- New arrays (layouts asserted in Rust and C):

| Record | Size | Fields: name `C type` (offset) |
|---|---:|---|
| `UcMotion` | 80 | `size` `uint32_t` (0), `version` `uint32_t` (4), `entity` `uint64_t` (8), `generation` `uint64_t` (16), `s_um3600[3]` `int64_t` (24): the position remainder within the published millimetre in s-units (0 to 3,599,999), `vel_v[3]` `int64_t` (48) in v-units, reserved `uint64_t` (72) |
| `UcActuation` | 88 | `size` (0), `version` (4), `entity` `uint64_t` (8), `generation` `uint64_t` (16), `mode` `uint32_t` (24), reserved `uint32_t` (28), `demanded[6]` `int32_t` (32), `applied[6]` `int32_t` (56), `pilot` `uint64_t` (80) |

- `UcMotion` covers every entity. With `pos_mm`, the exact position is `pos_mm × 3,600,000 + s_um3600`, negative
  positions included (the floor convention). Ship frames take their translation from their owner's row.
- `UcActuation` covers every ship. Both arrays are in entity id order.
- **Prefixes.** `UcBuffers` v3.2 (120 bytes) adds both triples after the tombstones; `UcPublication` v3.2 (128) adds
  `motion_count` and `actuation_count`. The two arrays are covered together by one prefix, per F1's rule; v3.1 callers
  get neither.
- `UC_TOO_SMALL` and resync as in F1.
- **Checkpoint.** The registry encoding goes to version 2 (orientation, angular velocity, pilot, latched demand). The
  checkpoint ceiling is recomputed and published.
- **Tests:** v3.1 and v3.2 callers, a library emulated as older, guard bytes, negative positions, mixed coverage
  refused.
- The game builds, and its corpus run equals `uc-bot`.

**Cost.** µs per entity-tick with 1,000 flying, turning ships, on Windows and Arch, against §2.4's 3 µs at p99. A miss
is reported and investigated before PR 2.

## 6. Swept contact (PR 2): scope fixed now, detail reviewed before it starts

**In F4** (F0: generic anti-tunnelling):
- a ship's hull against static environment geometry in its own parent frame;
- environment sections attached to content frames (a field F3 fills; tests set it).

**Translation.** A swept hull box (`contact::hull_box` of the vehicle section), at the tick's start orientation, against
the environment's hull, deck and grid layers, with apertures in their current state. `contact.rs` already runs this,
in millimetres.

**Rotation.** Covered conservatively: the box is inflated by the largest displacement any hull corner makes under the
tick's rotation (half-diagonal × |Δθ|). A rotating ship therefore cannot pass into geometry in the tick it turns.

**Response.**
- The position stops at the first contact along the sweep less a **declared clearance of 1 mm**. This is a game rule,
  separate from the contact gate's 2 mm verification tolerance.
- The velocity component into the hit normal becomes zero; the tangential component is kept.
- The first hit is ordered by distance, then object index, then triangle index.
- Zero travel is skipped. A ship already overlapping may only move out (motion into the overlap is removed).

**Precision.** `contact.rs` reports millimetres and ppm normals. PR 2 states the error bound this gives on the lattice
and quantizes the stop point to it.

**Left to F7:** pad grants, gear support, landing decisions, route clearance, ship-against-ship contact and moving
environments.

**Tests:**
- a maximum-speed approach into a pad (19.9 m per tick) does not tunnel;
- a grazing pass keeps tangential speed;
- rotating in place next to a wall;
- a transformed environment;
- several simultaneous hits;
- an initial overlap.

## Register (§4)

- **Motion lattice:** acceleration 1 µm/s², velocity 1/60 µm/s, position 1/3,600 µm. Replaces 1 mm/s and F1's
  sixtieths of a millimetre, with the creep evidence.
- **Orientation:** an `i32` quaternion scaled by 2³⁰, canonical sign, unit within 2⁶⁰ ± 2³⁴.
- **Angular rate:** 1 µdeg/s.
- **Rounding points:** the six of §2, and only those.
- **Demand hold:** at most 600 ticks.
- **Contact clearance:** 1 mm (declared, PR 2).
- **Declared rules:** the boost box and the angular remainder.
- **Reference-model parameters:** each one cited to a record field or to an F2 §3 declared rule.

## Not in F4

- Gravity, atmosphere and aerodynamics values (F5).
- Quantum travel (F6).
- Landing rules and ship-against-ship contact (F7).
- Input and presentation (F9).
- The flight-control fence inside canonical grants (Phase 2).
- Our own atmospheric model (after Phase 1, D21).
