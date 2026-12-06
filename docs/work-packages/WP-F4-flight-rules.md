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

Design review: Terra r1 and r2, Astra r3 to r5 (`out/review/f4-brief-*.md`); r5's verdict was to implement. PR 1's
verification is `viewer/verification/WP-F4.md`. **F4 is done only when PR 2 passes.**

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
    fn step(&Params, &State, &Kinematics, &Control, &Environment) -> Step { linear: Hold | Change(dv_body), dw_body, state, actuation }
    fn capabilities(&Params, &State, &Kinematics, Mode, &Environment) -> Capabilities
}
```

**Units and frames.** All are integers on the lattice of §2.
- One call per ship per tick, from the state the tick's stage 1 left (the snapshot of §2).
- `Kinematics`: the ship's pose in its parent frame (exact position, orientation), its velocity in the parent frame
  and its body angular velocity.
- `Control`: the latched demand (§3). It is in the body frame and expressed in the model's terms.
- `Environment`, in the parent frame: gravity (µm/s²), whether inside the atmosphere, air density (mg/m³), and wind
  velocity (lattice velocity units).
- **The step returns** either a linear `Hold` (the velocity stays exactly as it is, gravity included) or a change of
  velocity in the body frame (`dv_body`), plus the angular change `dw_body`, never a pose. Angular integration happens
  in either case. The shared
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

**Capabilities**, given the model's state, the ship's pose, the effective mode and the environment. The effective
mode is the latched demand's while it is live (§3), and SCM once it has expired or lost its pilot.
- `hover`: whether the ship can hold position at zero airspeed.
- `min_flying_speed`, in µm/s.

For the reference model:
- The controller's feasible thrust set is the box of per-direction limits in the body frame.
- The box is the effective mode's: SCM limits for SCM, maximum and precision; boost limits for boost.
- `hover` is true when, for the ship's **current** orientation, `−g_b` lies inside that box by the **exact gravity
  test** of §4. This is the same test as the control law's hold.
- `hover_if_turned` is true when the box's largest corner magnitude² `Σ max(a⁺_i, a⁻_i)²` is at least `|g|²` (exact
  integers). Because the exact test uses the exact rotation the stored quaternion represents, which preserves `|g|`,
  `hover` implies `hover_if_turned`; a test checks it on the counterexamples of review r4.
- `min_flying_speed` is zero.

With F4's zero gravity every ship hovers, as F0's seam states. With F5's gravity the answers come from the thrust
records. Tests cover gravity below, at and above the available thrust, a rotated ship and a direction with zero thrust.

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
| Position | 1/3,600 µm (the *s-unit*) | `i128` | admitted per component: `[i64::MIN × 3,600,000, (i64::MAX + 1) × 3,600,000 − 1]`, exactly the `i64` published millimetre (below 2⁸⁵) |
| Angular acceleration | 1 µdeg/s² | `i64` | |
| Angular velocity | 1/60 µdeg/s (the *w-unit*) | `i64` | admitted: \|component\| ≤ 2⁴⁰ w-units (about 18,325 °/s) |

- **Exact:** a tick adds an acceleration `a` µm/s² to a velocity as exactly `a` v-units (a × 1/60 s), and a velocity
  `v` v-units to a position as exactly `v` s-units. An angular acceleration `α` µdeg/s² changes an angular velocity
  by exactly `α` w-units. These checked integer additions are the only operations called exact.
- Everything else (rotations, controller decisions, conversions, publication) rounds as the table below states.
- F1's position in sixtieths of a millimetre becomes s-units (× 60,000).
- F1's velocity in mm/s becomes v-units (× 60,000). `UC_THRUST`'s mm/s payload is converted the same way.
- The register row "velocity lattice 1 mm/s" is re-registered. Its creep condition is what forced the change: at
  1 mm/s, a ship creeping at 1 mm/s while yawed 30° has a parent velocity that cannot be represented, and the error
  grows by up to 0.5 mm per second.

### Every operation that rounds

"Half away" rounds to the nearest integer, ties away from zero. "Truncate" rounds toward zero. Divisions are `i128`
divisions after checked `i128` products, in the order written.

| # | Operation | When | Rounding | Bound / overflow |
|---|---|---|---|---|
| 1 | Thrust (mN, the **sum** over a direction's assigned ports) ÷ mass (g) → µm/s²: `thrust × 10⁶ ÷ mass` | once per asset | half away | sum ≤ 2⁴⁰ mN, else the content is refused: product < 2⁶⁰ |
| 1b | Afterburner multipliers: `limit × multiplier_ppm ÷ 10⁶`, for each boost speed, acceleration and angular limit, applied to the limit already in canonical units (rows 1, 2) | once per asset | half away | result ≤ 2⁴⁰ |
| 2 | Record speeds and rates → v- and w-units: `mm/s × 60,000`, `µdeg/s × 60` | once per asset | exact | |
| 3 | Demand ppm × limit (v- or w-units) ÷ 10⁶; precision-mode `i64` targets are clamped to the SCM limit first | every tick in stage 3, from the latched demand and the current mode's limit | truncate (never above the limit) | < 2⁶⁰ |
| 4 | Magnitude cap (§4) | every tick in stage 3 | truncate | squares of values < 2⁶⁰: sum < 2¹²² |
| 5 | Rotation matrix from a quaternion (`i128`, 2⁶⁰ scale) → 2³⁰ scale | once per tick per ship, at the snapshot | half away | |
| 6 | Parent → body rotation of the velocity and of gravity, for the controller's decision only | stage 3 | half away | velocities ≤ 2⁶³ × 2³⁰ < 2⁹⁴ |
| 7 | Body → parent rotation of `dv` | stage 4, only when `dv ≠ 0` | half away | as 6 |
| 8 | Orientation integration and normalisation (`f64`, `libm`) | stage 4, only when ω ≠ 0 | half away, then canonical sign | unit-scale values only |
| 9 | Rotated reframe: each link's rotation of position, velocity, orientation and rates (below) | once per link per reframe | half away | positions ≤ 2⁸⁵; a rotating link needs `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²` (WP-F5 §2.4, replacing `‖d‖ ≤ 2⁵²`) |
| 10 | Publication to `vel_mm_s`, `angular_velocity` (µdeg/s) and `sub_mm` | each publication | half away for rates; floor for `sub_mm` | |
| 11 | Actuation fractions (ppm) | each publication | truncate | a zero limit gives 0 demanded and 0 applied |

- **Parameter bounds, enforced when content is admitted:** every speed limit, acceleration limit and angular limit at
  most 2⁴⁰ of its unit (v-, µm/s²- or w-units), after row 1b. Content outside them is refused at session creation. So
  targets stay below 2⁶⁰ (row 3) and the cap's sum of squares below 2¹²² (row 4).
- **Wide intermediates.** A rotated measurement `u` (row 6) and the controller's `t − u − g_b` stay `i128` through the
  clamp; only the clamped result is narrowed, and it fits by the limits above.
- A steady velocity is never rotated and re-rounded: row 7 applies to `dv` only, and a hold (§4) applies nothing.
- **Overflow.**
  - The integrator saturates position at the admitted interval, velocities at the `i64` range and angular velocity at
    ±2⁴⁰ w-units. A state the integrator can reach is therefore always one that publication and restore accept.
  - A create, a reframe or a restore that would exceed an admitted bound is denied or refused.
  - Parameters that would overflow refuse the content at session creation.

### Orientation

**Representation.** A quaternion `(x, y, z, w)` of `i32` components scaled by 2³⁰, the ship's orientation in its
parent frame.

**Canonical form:**
- `w > 0`; or `w = 0` and the first non-zero of `x, y, z` is positive.
- `|q|²` within 2⁶⁰ ± 2³⁴, which means unit length to about 1 × 10⁻⁸.

**Validation.** A `UC_CREATE` orientation of all zeros is the identity. Anything else is normalised and canonicalised,
or the create is denied when it is zero-length after the `i32` read. The same normalisation and canonical sign apply
after a reframe (row 9). A restore with a non-canonical quaternion is refused.

**Normalisation** (row 8). Convert to `f64`, divide by the `libm` square root of the sum of squares, scale by
2³⁰, round, then canonicalise the sign. This is the only `f64` path on orientation. Its inputs are bounded unit-scale
values, never positions, and it follows §3's no-FMA contract.

**Integration** (stage 4).
- If the body angular velocity is zero, the orientation is untouched: a stationary pose never re-normalises.
- Otherwise `q' = normalise(q ⊗ (cos(θ/2), sin(θ/2) · ω̂))` with `θ = |ω| Δt`, computed in `f64` with `libm` from the
  quantized values.

**Angular velocity.** Body rates about X (roll), Y (pitch) and Z (yaw) relative to the parent frame, in w-units
(1/60 µdeg/s, `i64`); `q_ω` = 1 w-unit. A tick adds `dw_body` exactly. The ABI publishes µdeg/s (row 10).

### Integer rotation

- A rotation matrix is derived from a canonical quaternion with the homogeneous formula, each entry divided by the
  quaternion's actual `q·q`: for example `R₁₁ = (w² + x² − y² − z²) ÷ (q·q)`. The numerators are in `i128` and the
  entry is rounded half away at scale 2³⁰. The matrix is then within 2⁻³¹ per entry of the exact rotation that the
  stored quaternion represents, whatever the accepted norm error. In the declared `(x, y, z, w)` order, a restored
  `(0, 0, 0, 2³⁰ + 7)` gives the identity exactly and `(2³⁰ + 7, 0, 0, 0)` gives `diag(1, −1, −1)` exactly.
- Rotating a vector multiplies in `i128` and divides by 2³⁰, rounding half away from zero.
- With positions at most 2⁸⁵ s-units and a matrix entry at most 2³⁰, every product stays below 2¹¹⁶ and a row sum below
  2¹¹⁸.
- No position ever goes through `f64`.
- **Not an exact inverse.** Quantised `R` and `R⁻¹` (the transpose of the quantised matrix) are not exact inverses.
  - Bounds are **Euclidean** (‖·‖₂), never per component. Let ε = 3 × 2⁻³¹, the Frobenius norm of the matrix's entry
    error.
  - **One rotation** of an input `x` that already carries an error `e_in` gives
    `e_out ≤ (1 + ε) e_in + ε ‖x‖₂ + √3 ⁄ 2`, the last term being the three half-away roundings.
  - **A round trip**, a link and a chain apply this recurrence step by step, in the order the code rounds; translation
    adds no error. The bound is the recurrence's value, not a closed form, and tests compute it per case.
  - Tests check it on random quaternions, on the review r4 counterexample (`q = (619984878, −133462019, −766999440,
    403038466)`, `r = 2⁴²(1, 1, −1)`) and on the restored-norm cases above.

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

**Ordinary ticks: children are carried.** An entity in a ship frame keeps its frame-relative position and velocity
while the ship moves, accelerates or turns. No frame acceleration, centrifugal or Coriolis terms act on it. This is a
declared rule: the ship's interior is its own world, as walking aboard requires (F8). The rotating-frame terms below
apply only when an entity changes frame.

**Child to parent**, for a point at `r`, velocity `u` and orientation `Q` in a ship frame:
- `r' = p_s + R_s r`
- `u' = v_s + R_s u + Ω_s × (R_s r)`
- `Q' = R_s Q`
- body angular velocity `ω'_body = ω_body + Q⁻¹ R_s⁻¹ Ω_s`

**Parent to child** is the inverse of these equations, using the transposed quantised matrix: an approximate inverse,
within the bound above.

**Numerics of a link** (row 9).
- Each link of the chain is applied in turn, and the following rounding sequence is applied once per link:
  1. `R_s r`, `R_s u` and `Ω_s = R_s ω_s` are each rounded to integers (row 9);
  2. the cross product uses those rounded `Ω_s` and `R_s r`, and is rounded once;
  3. the sums `p_s + R_s r` and `v_s + R_s u + Ω_s × (R_s r)` are exact.
- **The cross term's error** is `k (‖Ω‖ e_Rr + ‖R r‖ e_Ω + e_Ω e_Rr) + δ_k k ‖Ω‖ ‖R r‖ + √3 ⁄ 2`, where `k` is the
  coefficient, `δ_k` its relative error, and `e_Rr`, `e_Ω` the rotation errors from the recurrence. It joins the
  velocity's recurrence for the next link.
- **The cross product** `Ω × (R r)` must come out in v-units: s-units per tick. It multiplies `Ω` in w-units by the
  radians per tick of one w-unit, π ÷ (180 × 3,600 × 10⁶), at scale 2⁶². That constant is 22,358,085: an `i64` in the
  code, derived and checked by a test, with relative error below 2⁻²⁴.
  - The cross product is formed from `Ω_w × (R r)` in `i128`, multiplied by the constant and divided by 2⁶², rounding
    half away once per component.
  - Each product stays below 2¹¹⁷, and the cross-product difference below 2¹¹⁸.
  - **Test:** a perpendicular offset of 1 m at 1 °/s contributes 0.0174533 m/s.
- **The rotating-link bound** (re-registered by WP-F5 §2.4, PR 1; it replaces F4's `‖d‖ ≤ 2⁵²`, about 1,251 km):
  - `‖Ω‖ ≤ 2⁴⁰` w-units (unchanged, per component and in squares), checked first; a link with `Ω = 0` has no cross term
    and no further check;
  - then **`max |Ωᵢ| · max |dᵢ| ≤ 2⁹²`**, one exact `u128` product (equality admitted), where `d` is the offset the
    cross term uses (`R r` going up, `r' − p` going down). That is what the cross product's arithmetic needs: each
    `Ω_j d_k` is at most 2⁹², their difference 2⁹³, and its product with the constant below 2¹¹⁸.
  - Every link F4 admitted stays admitted (its max-norms multiply to at most 2⁹²); on diagonals the max-norm form
    admits up to 3 × the Euclidean product, which the arithmetic still fits. The error terms above keep F4's Euclidean
    norms.
  - A reframe that fails the bound is denied. **Body links** (WP-F5 §2.4) are rotating links under the same rule: a
    spinning body frame's link is these equations with the body's `t`, `m`, `q(tick)` and fixed `Ω`, and zero
    translation velocity.
- The body-rate term `Q⁻¹ R_s⁻¹ Ω_s` uses the integer rotations of row 5.
- **Tests.**
  - Large offsets up to the bound.
  - Maximum rates.
  - Nested chains of three rotating ships.
  - Round trips within the stated bound.

**Contact** changes no angular velocity (PR 2 may revisit).

**Tests.** Independently calculated nested cases, with non-zero offsets and rotation, in both crossing directions and
with swapped ids. A body leaving a rotating ship keeps its inertial velocity, `ω × r` included.

## 3. Pilot authority and demand

**Pilot (`UC_PILOT`).** Ships gain a canonical pilot state `(holder, epoch)`: the holder (zero when vacant) and the
latest registrar epoch seen for the ship's `FlightControl`. The state is kept and checkpointed per incarnation, and a
vacant pilot keeps its epoch.
- **Payload:** `actor` (`u64`, zero to clear), `flight_epoch` (`u64`). The header's subject fence names the ship
  incarnation.
- **A transition carries the registrar's post-transition state**: `(holder or zero, epoch)`. The registrar advances
  the epoch on every grant, release, expiry and handoff (`grants.rs`); a renewal only extends the lease and keeps the
  epoch, so it emits no `UC_PILOT` and a latched demand stays valid across it. A transition applies only when its epoch is
  greater than the stored one, and then replaces the state. A delayed copy of any earlier transition (epoch ≤ stored)
  is a terminal `STALE`. So a delayed grant never revives a released ship, and a delayed release never clears a newer
  grant.
- **Trusted input.** When the session is bound to a registrar, `uc_submit` refuses `UC_PILOT` from callers
  (`UC_BAD_COMMAND`). The host submits it itself whenever the registrar grants, releases,
  expires or hands off `FlightControl` for a ship of this session, never on a renewal. It goes into the log like any command, so replay
  sees the same authority changes at the same ticks.
- An unbound session (offline, toy, corpus) accepts `UC_PILOT` from its caller.
- **Amended by WP-F9 PR 1 (§4.2), strict sessions:** a session opened by `uc_create_strict_with_pack` reads only the
  handles it registered: for each live ship it registered, `lease(ShipFlight(h))`, queueing `UC_PILOT` when that epoch
  exceeds the ship's stored pilot epoch; no pilot floor; pending transitions coalesced by `(ship, generation)`, so an
  older generation's queued transition executes `STALE`; a ship it has not registered gets no transition at all.
  Legacy sessions (every `uc_create` / `uc_create_with_pack` session) are unchanged.
- Destroying or re-creating the ship clears it (a new incarnation has no pilot).

**Demand (`UC_DEMAND`).** Its subject is the ship.

| Payload field | Type | Meaning |
|---|---|---|
| `pilot` | `u64` (offset 0) | actor id |
| `flight_epoch` | `u64` (8) | the pilot's epoch |
| `linear[3]` | `i64` (16) | ppm of the axis limit in that direction (−10⁶ to 10⁶); in **precision mode**, v-units directly |
| `angular[3]` | `i32` (40) | ppm |
| `mode` | `u32` (52) | SCM 0, boost 1, maximum 2, precision 3 |
| `hold_ticks` | `u32` (56) | how long the demand holds, 1 to 600 |

- Every other byte is zero; values out of range are `UC_BAD_COMMAND` at admission.
- In a bound session the host also requires `pilot` to be the session's own actor (`UcConfig.actor`), so a demand is
  bound to the authenticated actor.
- `pilot` must be non-zero (`UC_BAD_COMMAND` at admission).
- Executed in log order, it is applied only when the ship's pilot is occupied and `(pilot, flight_epoch)` equals its
  `(holder, epoch)`; otherwise it is a terminal `STALE`.
- An applied demand is latched with its authorising `(pilot, flight_epoch)` and `expires = tick + hold_ticks`.
- At the start of stage 3 the latched demand counts as zero unless it has not expired, the pilot is occupied, **and**
  its authorising tuple still equals the ship's `(holder, epoch)`.
- So a released lease, a handoff to a new pilot or epoch, and a disconnect (no refresh) each stop the old demand at the
  tick the change executes, or within its hold.
- The game sends a demand every frame with a short hold (§4 of F9). Tests may hold up to 600 ticks, the lease TTL.

**Precision mode** carries the linear target directly in v-units (`i64`), each axis clamped to ±the SCM limit. A
docking demand of 1 mm/s is then exactly 60,000 v-units, not a ppm of a 203 m/s limit. Tests cover both signed
endpoints of `i64` and SCM limits above 35.8 m/s (beyond any `i32`).

**Tests.**
- Delayed demands across a pilot change.
- A handoff before the old demand expires: it stops at the handoff tick.
- A delayed clear after a newer grant (`STALE`, the new grant kept); a delayed grant after a newer one.
- Grant, clear, then a delayed copy of the grant: `STALE`, the ship stays vacant; the same with a restore while vacant.
- A renewal while a demand is held: the demand continues, and no `UC_PILOT` is logged.
- A demand with `pilot` zero: refused at admission, including after a clear and after a restore while vacant.
- `UC_PILOT` refused from callers of a bound session; a demand naming another actor refused.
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
- **The cap never overshoots.**
  - Let `L = ⌈√(Σ t_i²)⌉`: the floor integer square root, plus one unless its square is exact.
  - When `L > cap`, each `t_i` becomes `t_i × cap ÷ L`, truncated toward zero. Then `|t'| ≤ |t| · cap ÷ L ≤ cap`.
  - Tests cover diagonals, the cap boundary, and `cap = 1` with `t = (1, 1, 0)` (giving `(0, 0, 0)`).

**Control law** (per tick).
- **Error.** `e = t − u`, where `u` is the parent velocity rotated into the body frame (row 6; used only to decide,
  never stored).
- **Gravity.** `g_b` is the parent gravity rotated into the body frame (row 6). Gravity in µm/s² is v-units per tick.
- **The exact gravity test.** Hold and `hover` decide whether `−g_b` lies in the box without the quantised matrix.
  The homogeneous matrix's integer numerators `M` (row 5, before division by `q·q`) give `n = −Mᵀ g` in `i128`, and
  each `n_i` is compared with the signed limit × `q·q`: `−a⁻_i × q·q ≤ n_i ≤ a⁺_i × q·q`. With `|q|² < 2⁶²`, `|g| ≤ 2⁴⁰`
  and limits ≤ 2⁴⁰, every term stays below 2¹⁰⁴. The rounded `g_b` (row 6) is still what the control law subtracts.
- **Hold.** If every `|e_i| ≤ 1` and the exact gravity test passes, the step returns `Hold`. The
  integrator leaves the velocity exactly as it is and applies neither gravity nor thrust. A reached target, with
  gravity the ship can bear, therefore never drifts. With F4's zero gravity every reached target is a hold. During a
  hold the actuation summary reports the compensating thrust, `−g_b` (row 6) as ppm of each direction's limit.
- **Otherwise:**
  - the controller asks `dv_i = clamp(e_i − g_b,i, −a⁻_i, +a⁺_i)`;
  - the integrator applies `R dv` (row 7) plus the parent gravity `g`, exactly;
  - saturation is decided after the hold test, so gravity beyond thrust is never hidden. The velocity changes by
    `g + R·dv`, where `dv` is the clamped thrust.

**Angular control** (per body axis, w-units).
- The limit is the record's angular rate in w-units (row 2); in boost it is multiplied by the `angular_velocity`
  afterburner multiplier once, at admission (row 1b). Per tick the target is `demand_i × limit_i ÷ 10⁶`, truncated
  (row 3). No multiplier is applied after row 3.
- The change is `clamp(target − ω, ±rotation_max_accel_i)`. An angular acceleration in µdeg/s² is w-units per tick, so
  the limit applies exactly for any record value.
- The model keeps no state.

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
  - R7: 2 q_ω ÷ Δt plus 1 ppm, with q_ω one w-unit. It is measured on the exact angular velocity in `UcMotion`, not on
    the µdeg/s publication.
  - The 600-tick hold and the 3,600-tick stall bound are unchanged (the stall quantum is now 1 v-unit).

**Docking creep.**
- **The run.** Precision demands of 1, 7 and 30 mm/s per axis, ship yawed 30° and rolled 45°, reversals every 20 s,
  10 minutes, through the session.
- **The oracle.** The travel the accepted demands command, computed independently in exact rational arithmetic, in
  the parent frame.
  - **Rotation.** The ship's accepted integer quaternion `q` defines the rational rotation (the homogeneous matrix
    divided by `q·q`), so the 30° and 45° poses are exact rationals, not irrational ideals.
  - **Velocity.** Each tick `v_next = v + R · clamp(t − Rᵀ v, −a⁻, +a⁺)`, the clamp in body axes, all in exact
    rationals, with `R` the rational rotation and `t` the accepted demand's target.
  - **Position.** Then `p_next = p + v_next`, the integrator's order, with no lattice.
- **The error budget, predicted before the run:**
  - row 6 (the decision's rotation, at most 1 v-unit per axis, which can delay arrival by one tick);
  - row 7 (each non-zero `dv` rotation, at most 1 v-unit per axis, only during the transient ticks after each
    reversal);
  - row 5 (matrix quantisation, 2⁻³⁰ relative);
  - the velocity error kept on **every hold tick**, in the parent frame: a hold allows `|e_i| ≤ 1` on the **rounded**
    body velocity, so the true body error is at most 1.5 v-units per component plus the matrix error `ε ‖v‖₂`. Rotated
    into the parent frame that is at most `√3 (1.5 + ε ‖v‖₂)` v-units, Euclidean, accumulated on every hold tick
    (about 0.026 mm over 600 s at docking speeds);
  - row 10 (the published floor, up to 1 mm).

  The PR reports the predicted budget and the measured error side by side.
- **Acceptance:**
  - the internal position (s-units) within the predicted budget of the oracle;
  - the published position within one published quantum (1 mm), which is how this brief reads F0's "within one
    quantum" now that the lattice is finer;
  - never stalled.

**Determinism vectors** (both targets):
- ties at every row of the rounding table;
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
- Capability `UC_CAP_FLIGHT` = 8192. New commands: `UC_PILOT` (19) and `UC_DEMAND` (20). Record versions stay 3.
- `UC_CREATE` gains its orientation: `orientation[4]` (`int32_t`) at payload offset 64. An old library refuses a
  non-zero one, so callers check the capability.
- `UcEntityView.orientation` and `.angular_velocity` are filled.
- New arrays (layouts asserted in Rust and C):

| Record | Size | Fields: name `C type` (offset) |
|---|---:|---|
| `UcMotion` | 96 | `size` `uint32_t` (0), `version` `uint32_t` (4), `entity` `uint64_t` (8), `generation` `uint64_t` (16), `s_um3600[3]` `int64_t` (24): the position remainder within the published millimetre in s-units (0 to 3,599,999), `vel_v[3]` `int64_t` (48) in v-units, `ang_w[3]` `int64_t` (72) in w-units |
| `UcActuation` | 88 | `size` (0), `version` (4), `entity` `uint64_t` (8), `generation` `uint64_t` (16), `mode` `uint32_t` (24), reserved `uint32_t` (28), `demanded[6]` `int32_t` (32), `applied[6]` `int32_t` (56), `pilot` `uint64_t` (80) |

- `UcMotion` covers every entity. With `pos_mm`, the exact position is `pos_mm × 3,600,000 + s_um3600`, negative
  positions included (the floor convention). Ship frames take their translation from their owner's row.
- `UcActuation` covers every ship. Both arrays are in entity id order.
- **Prefixes.**
  - `UcBuffers` v3.2 is 120 bytes. It adds `motions` (pointer, 88), `motion_capacity` (`uint32_t`, 96),
    `motion_stride` (100), `actuations` (pointer, 104), `actuation_capacity` (112) and `actuation_stride` (116).
  - `UcPublication` v3.2 is 128 bytes. It adds `motion_count` (`uint32_t`, 120) and `actuation_count` (124).
  - The two arrays are covered together by one prefix, per F1's rule; v3.1 callers get neither.
- **Legacy fields.**
  - `sub_mm` = `floor(s_um3600 ÷ 60,000)`.
  - `vel_mm_s` = `v ÷ 60,000`, half away.
  - `angular_velocity` = `ω ÷ 60` µdeg/s, half away.
- Every publication is a full baseline: both arrays are in each one, resyncs included.
- `UC_TOO_SMALL` writes only the header with all counts, and consumes no cursor; mixed coverage is `UC_INVALID`. As in
  F1, tested for both arrays.
- **Checkpoint.** The registry encoding goes to version 2 (orientation, angular velocity, pilot, latched demand). The
  checkpoint ceiling is recomputed and published.
- **Tests:** v3.1 and v3.2 callers, a library emulated as older, guard bytes, negative positions, mixed coverage
  refused.
- The game builds, and its corpus run equals `uc-bot`.

**Cost.** µs per entity-tick with 1,000 flying, turning ships, on Windows and Arch, against §2.4's 3 µs at p99. A miss
is reported and investigated before PR 2.

## 6. Swept contact (PR 2): scope fixed now, design reviewed before it starts

F4 is not done until PR 2 passes. Before PR 2 starts, its design is written into this section and reviewed, against
what PR 1 built:
- the conservative rotational query and its response (whether the orientation stops, or the tick is subdivided);
- the pivot offset of the hull-box centre;
- zero translation with rotation;
- initial overlap;
- the layer selection;
- environment transforms;
- ties;
- a quantified millimetre and normal error bound.

### Design (PR 2, written after PR 1 merged; r7 after design reviews r1–r6)

Reviews: Terra r1 and r2 (`out/review/f4b-design-terra.md`, `-terra2.md`), Astra r3 to r6 (`-astra3.md` to `-astra6.md`).
The design is
**conservative advancement on lower bounds**:
- every distance the rules use is a proven lower bound on the true distance;
- every interval of the tick's motion is covered either by distance and the motion's Lipschitz bound, or by one fixed
  separating axis with a curvature bound;
- a ship intersecting a surface, confirmed or shallowly, may only translate out of or along it;
- a ship whose start cannot be classified safely holds still for the tick;
- every committed pose is re-checked exactly as the next tick will see it, with the tick's start pose as the fallback.

No upper bound on how short of a surface a ship stops is claimed (the tests report it).

**Where contact runs.** Stage 5 of each ship's step (`Rules::step`), after the integrator. It uses:
- the ship's state at the start of stage 3: pose `p₀`, `q₀`;
- the integrated end of the tick: `p₁`, `q₁ = q₀.integrate(ω₁)`, `v₁`, `ω₁`.

It reads only the ship's own state and the session's immutable content. Bodies have no contact in F4 (walking is F8).

**Geometry** (unchanged from r1–r3, which the reviews accepted):
- **Environment.** A content frame may name one environment section (`ContentFrame.environment`, an ordinal among
  the bundle's environment sections, validated by `Content::new`). Its pack millimetres are the content frame's
  coordinates. A ship has contact only while its parent frame is such a frame. A session derives its content frames
  from its bundle (as amended in implementation, below).
- **Layers.** `Hull` and `Deck`, in one traversal in object order; not `Grid`.
- **Apertures.** Their pack's `initial_open` state (rest triangles without open geometry).
- **Degenerate triangles** are skipped.
- **The ship.** The hull box of its vehicle section, decoded once per asset: centre `c` (offset from the pivot) and
  half extents `h`. No hull collision means no contact.
- **Admission.** `‖c‖ + 3‖h‖ ≤ 2²⁸` mm; content beyond it is refused.

**The tick's motion**, for `τ` in [0, 1]:
- `p(τ) = p₀ + τ (p₁ − p₀)`;
- `q(τ) = q₀.integrate_fraction(ω₁, τ)`, a turn about `ω̂₁` at constant rate, with `q(1) = q₁` exactly.

Samples are the quantized poses at `τᵢ = i ÷ n`.

**Constants and bounds.**
- **M**, the motion bound: `⌈‖p₁ − p₀‖⌉ + ⌈R θ⌉` mm, rounded up, with `R = ⌈‖c‖ + ‖h‖⌉` and
  `θ = ‖ω₁‖ × RAD_PER_W_TICK`. No box point moves more than `M ÷ n` within one interval.
- **The world turn axis.** `ω₁` is body rates, so the turn's world axis is `k = R(q₀) ω̂₁`. Under the turn about `k`,
  a box point at offset `r` from the pivot has projected acceleration `−θ² u·(r − k(k·r))`, of magnitude at most
  `R θ² |u × k|`.
- **Curvature along an axis.** For a fixed oriented world unit axis `u`, `εᵤ = R θ² |u × k| ÷ (8 n²)` mm, rounded up to
  10⁻³ mm. Within an interval a box point's projection rises at most `εᵤ` above its chord. The box's support (a maximum
  over its points) inherits that bound. A rotation about `u` itself (a yaw about a level deck's normal) costs nothing.
- **n**, the number of samples: `clamp(max(⌈M ÷ S⌉, ⌈θ √(R ÷ (8 ε_max))⌉), 1, 256)`, with spacing S = 100 mm and
  ε_max = 0.05 mm.
- **C**, the declared clearance: 1 mm.
- **Q = 2 mm**, the evaluation error bound.
  - It bounds the difference between a computed separation and the true one, for poses within the narrow-phase region
    below.
  - It covers the matrix's entry error (≤ 0.375 mm under admission) and a sample's quaternion against the ideal path
    (≤ 0.5 mm).
  - It covers `f64` evaluation of coordinates below 2³⁴ mm after rebasing (each operation's relative error 2⁻⁵³ on
    values below 2³⁶, at most 40 operations per separation: below 0.01 mm).
  - It covers the response position's truncation (≤ √3 ÷ 3,600 µm). Total below 0.9 mm.

**Gaps (lower bounds).** For a pose and a triangle T:
- **Narrow phase.** `ĝ(T)` is the largest computed separation over the candidate axes: the triangle normal (exact
  `i128` cross product of integer edges, then `f64`), the box's three face axes, and the nine edge crosses.
  - An edge cross is skipped when its squared length is at most 2⁻⁴⁰ × the product of its factors' squared lengths.
    Skipping an axis can only lower `ĝ`, so the bound stays sound.
  - A separation is `(min over T of u·t − max over the box of u·x) ÷ ‖u‖` on the side where it is positive, and the
    true distance is at least `ĝ − Q`.
  - `ĝ ≤ 0` means the computation found no separating axis.
- **Far poses.** When the outward-rounded integer AABBs of the box (pivot ± R) and of the environment have a per-axis
  gap above `D = 2²⁴` mm on some axis, `ĝ` is the largest per-axis gap. That is an exact integer lower bound on the
  distance, and no `f64` is evaluated; rule (b) is not used at a far endpoint. Within D, coordinates are rebased on the
  environment AABB's integer centre, and every value stays below 2³² mm.
- **Evaluation.** Each separation is evaluated as `(min_t u·t − u·centre − Σₖ hₖ |u·aₖ|) ÷ ‖u‖` with an unnormalised
  `f64` axis `u` and its `libm` square root. Each of its at most 40 roundings is relative 2⁻⁵³ on magnitudes below
  2³⁶ mm·‖u‖. The total is below 0.001 mm, inside Q.

**The side of a triangle.** It is computed only in the narrow phase: after the far-pose test, for triangles within D,
where the bounds below hold. Any side a response needs outside that range uses checked arithmetic, and an overflow
means no side.
- **Value.** `s = n_T·(ĉ − t₀)` in `i128` s-units. Here `n_T` is the triangle's exact integer normal and `ĉ` is the box
  centre rounded once per component: the pivot plus `round(M(q₀) c ÷ q₀·q₀)`, from the homogeneous numerators, so
  within 0.5 s-unit of the exact rational centre.
  - Products stay below 2¹²⁴.
  - `ĉ` differs from the exact centre by at most 0.5 per component, so `|s − s_exact| ≤ ½ Σ|n_T,i|`.
- **Sign.** The side `σ` is the sign of `s` only when `|s| > ½ Σ|n_T,i|`. Otherwise the side is **uncertain**, and the
  triangle has none.

**Classes at the tick's start** (sample 0):
- **Clear:** `ĝ(T) > 0`. Its floor is `f_T = min(C + Q, ĝ(T))`, a computed value. It is absolute (C + Q) away from
  contact. Closer than that, it is the computed start gap, which the commit check below carries unchanged into the next
  tick (no ratchet).
  - When `ĝ(T) > Q` the true distance is positive.
  - When `0 < ĝ(T) ≤ Q` it may not be. The rules below still never let the computed separation fall below the start
    value, so the true separation along every certifying axis stays at least `ĝ(T) − Q`.
- **Intersecting (O):** `ĝ(T) ≤ 0`, the side is certain, and either:
  - **confirmed:** no candidate axis was skipped and every candidate separation is below `−Q`, so the two truly
    intersect; or
  - **shallow:** the box's computed separation from T's plane along `σ n_T` is at least `−Q`, so the true box
    reaches at most 2Q beyond that plane.
- **Hold:** any other triangle with `ĝ(T) ≤ 0` (an uncertain side, or a deep, unconfirmed overlap: a skipped axis, or a
  box deep across the plane beside an edge). The ship **holds** for the tick: position and orientation unchanged,
  velocity and angular velocity **zero**.

How the classes follow one another:
- A ship that starts clear stays clear or stops: its committed poses keep `ĝ ≥ f_T` by the commit check.
- A ship leaving an intersection straight out of a large plane can pass from confirmed through shallow to clear (one
  tick can also go from confirmed straight to clear).
- A hold can follow a placement, or an exit near a triangle's vertex or edge where the overlap stops being confirmed
  before it is shallow (review r6). The hold zeroes the velocities, and the ship stays until it is moved by other means.

**Intersection.** When any triangle is O (and none holds):
- the turn is stopped for the tick (`ω₁ = 0`, `q₁ = q₀`), so the motion is a pure translation and each plane
  separation is affine;
- the displacement `d = p₁ − p₀` keeps only motion that does not go into any O triangle's `σ n_T`;
- `d` is projected against each in order;
- at commit, the **exact committed** displacement (integer s-units) is checked against every O triangle's exact integer
  normal: `d·σ n_T ≥ 0`, in checked `i128` arithmetic. A failure, or an overflow, falls back to the start pose;
- an O triangle without a side allows no translation;
- the velocity is constrained the same way (below).

A ship intersecting a surface may move out of it or along it, never deeper along its plane.
- A confirmed one keeps its depth.
- A shallow one stays within 2Q of the plane.

Moving along a plane can widen the overlap across that triangle's edge; that is allowed, because the depth does not
grow. A clear triangle near it is protected by its own rules.

**Each interval `[τᵢ₋₁, τᵢ]` is safe for a clear triangle T** when either:
- **(a) Distance:** `ĝ_{i−1}(T) − ⌈M ÷ n⌉ ≥ f_T`. The start of the interval is far enough that no box point can come
  within `f_T − Q` of T during it.
- **(b) Axis certificate** (both ends within D): a candidate axis `u` of T, taken at `τᵢ₋₁` and held as the same fixed
  oriented unit vector in the world at both ends, satisfies `min(sᵤ(τᵢ₋₁), sᵤ(τᵢ)) − εᵤ ≥ f_T`. Here `sᵤ` is the
  computed separation along that same `u` at each end. Along a fixed
  axis the translation's contribution is affine and the turn's lies within `εᵤ` of its chord. So the true separation
  along `u`, a lower bound on the distance, stays at least `f_T − Q` over the whole interval.

(a) covers open space. (b) covers resting contact, sliding along a surface, lifting off and turning away. A box beside a
triangle's edge (clear, certified only by an axis that truly separates it) that slides into the triangle loses every
certificate and fails (a), so it is stopped.

The tick **blocks** at the first interval unsafe for some clear triangle: object order, then triangle order, over
boolean results.

**The commit check.** Before a pose is committed (the end of the tick, or a block's sample `j`), `ĝ` is recomputed at
that exact stored pose with the next tick's candidate axes, and it must be `≥ f_T` for every clear triangle. With it
come the exact displacement checks above. On any failure the ship keeps its start pose (`p₀`, `q₀`), with **zero**
velocity and angular velocity. This is what makes the floor hold across ticks: the next tick starts from a pose whose
computed gaps already meet it.

**Response at a block at interval i** (`j = i − 1`):
- **Position:** `p₀ + d × j ÷ n` per component in `i128` s-units, truncated toward `p₀`, where `d` is the possibly
  projected displacement.
- **Orientation:** the tested `q(τⱼ)`.
- **Angular velocity:** zero.
- **Velocity** (as amended in implementation, below). The active constraints are the blocking triangle's response
  normal at the stop pose (the candidate axis with the largest computed separation there, oriented from the triangle
  toward the box; none if no axis has a positive computed separation) and every O triangle's `σ n_T`. Each is normalised in `f64` and quantized
  to ppm.
  - `v₁` is projected against each in order: each component of a correction is rounded away from zero in the direction
    of the normal's component, in `i128`.
  - The result is then checked against all of them, in ppm. The safety-critical check is the displacement's, against
    exact normals; the velocity's ppm check only keeps it from pointing visibly inward.
  - If any `v′·n < 0` remains, or any component leaves the `i64` range, the velocity becomes **zero**.
  - A single representable projection is within 1 v-unit per component of the real one.
- **No block:** the end of the tick stands (with the initial-intersection projections, if any).

**Guarantees.**
- **Clearance.**
  - Over every accepted interval, for every clear triangle, the true separation along a certifying axis (or the true
    distance, under rule (a)) stays at least `f_T − Q`. Every committed pose meets the floor as recomputed.
  - When `f_T > Q`, that is a positive distance: the box neither touches nor crosses the triangle.
  - When `0 < f_T ≤ Q`, only the signed bound holds: the box may touch or overlap the triangle by up to `Q − f_T` along
    that axis (review r6's witness).
- **Intersection.** An intersection never deepens along its plane (exact integer check on a certified side). A shallow
  one stays within 2Q of it. A held start does not move.
- **Tunnelling.** For triangles with `f_T > Q`, no crossing is lost:
  - the far-pose bound is exact;
  - (a) and (b) cover each interval completely;
  - the samples are the tick's own motion.

  Closer starts are bounded by the signed bound above.
- **Normals** (as amended in implementation, below). A block's response normal is the candidate axis with the largest
  computed separation at the stop pose, from the triangle toward the box, quantized to ppm (within √3 × 0.5 × 10⁻⁶ rad
  of the computed direction). Its computed separation is positive, which places the box within Q of separating along
  it, not necessarily clear: in review r6's witness the computed X separation is positive while the exact box crosses
  the plane by one s-unit. On a face it is the plane normal. An intersected plane's
  normal is its exact integer normal, oriented by its certified side. No accuracy beyond quantization is claimed for an
  edge or vertex direction.
- **No slack bound is claimed.** Lower bounds can stop a ship short, for example when only a skipped near-parallel axis
  separates. The tests report the measured stopping distance; for a level pad approach it is one interval plus the
  floor.
- **Known limitations.**
  - A ship whose computed gap sits exactly at its floor cannot turn about an axis with `εᵤ > 0`, even away from the
    surface. It can always translate away, and can yaw about a level surface's normal.
  - A held placement keeps the ship until a later command moves it by other means (a reframe).
  - F7's landing cases revisit both.

**Determinism.** Integer inputs, rebased, and the exact far-pose bound. Scalar `f64` in a fixed operation order, with
`libm` for square roots and trigonometry and no fused multiply-add. Strict comparisons as written: a separation must be
strictly positive to count, and the near-parallel skip is defined above. Integer outputs, and a tie order over boolean
results. The corpus and `check_determinism.ps1` witnesses include contact.

**Cost.** Up to 256 samples per ship per tick, each against the AABB-culled triangles of the two layers. A broad phase
within an environment is F7's. F4 reports the 1,000-ship cost without contact (the existing measurement) and a contact
cost on the platform pack.

**Tests** (through the world; the corpus ones also through the session):
- **Speed.** A maximum-speed descent into the platform's pad does not tunnel. It ends at least C from the deck with no
  velocity into it, and the measured stopping distance is reported.
- **Grazing.** A grazing pass along the deck keeps its tangential speed (within 1 v-unit per component).
- **Resting contact.**
  - At rest on the deck, a slide along it, a lift-off and a yaw about the deck normal all proceed.
  - Pushing into the deck and pitching into it stop.
- **Beside an edge.** A box 1 mm beside a wall's edge, straddling its plane, slides into the wall and is stopped (both
  windings).
- **The near-full turn.** A small offset box turning almost a full revolution past a wall in one tick is stopped.
- **Confirmed intersection**, with both windings:
  - out and along are accepted, in is removed;
  - the corner case where ordered projection would restore an inward component falls back;
  - the partial commit whose truncation turns a tangent displacement inward falls back (review r4's witness);
  - the centre in the plane allows no translation;
  - no turn that tick.
- **Holds and shallow starts.**
  - Review r3's near-parallel triangle with its skipped axis holds.
  - A tangent start and a shallow overlap move out and along.
  - Review r5's exit from a 10 mm half-extent box at x = 1 mm to x = 10 mm passes through shallow to clear over the
    following ticks, without holding.
- **Review r4's witnesses.**
  - The 1,000 m offset box spinning about body Z with body Z horizontal is stopped (the world turn axis).
  - Review r5's corrected yaw fixture (last vertex (40, −10, 0)) keeps its start pose with zero velocity (the commit
    check).
- **Review r6's witnesses.**
  - The 12,005 mm box crossing by one s-unit (a clear start within Q) stays within its signed bound.
  - The side of a far triangle is not computed (no overflow).
  - The exit near a vertex holds on the next tick, with zero velocities.
- **Review r5's witnesses.**
  - The rounded-centre side case (both windings) has an uncertain side, so it allows no normal motion.
  - The overflowing displacement check falls back.
- **Corners and simultaneous contacts.** A corner, and two new contacts in one interval, resolved by object and triangle
  order.
- **Offset centre.** Rotating in place beside a wall with the centre offset from the pivot: toward it stops, away from it
  turns.
- **Transformed environment.** An environment on a translated content frame gives the same result as at the origin.
- **Apertures.** An aperture open and closed.
- **Geometry edge cases.**
  - The skipped near-parallel axis case (stops conservatively).
  - Values at the ceilings of M, n and ε.
  - Negative and large coordinates: the far-pose bound at, inside and beyond D, and a crossing from beyond 2⁴¹ mm.
- **Velocity.** Oblique projection rounding with negative components; the saturating example giving zero.
- **No contact.** A ship in the root or a ship frame; grid volumes do not block; a hull box beyond admission is refused.
- **Checkpoint and replay** across a contact.
- **Corpus.** `contact`, `contact-turn` and `contact-overlap` cases (toy content frame 1 carries the platform
  environment), equal on Windows and Arch.

### Changes made in implementation (PR 2)

Each follows from a test that failed against the approved design. Each keeps every stated guarantee, because each
pass runs the full procedure.
- **Exactly parallel edges.** An edge cross that is exactly zero (parallel edges, as an axis-aligned box over an
  axis-aligned deck gives) is no candidate: the face normals cover that pair. Only a nonzero near-parallel cross counts
  as skipped. Without this, every confirmed overlap of axis-aligned geometry would hold.
- **The response normal.** At a block, the response normal is the candidate axis with the largest separation of the box
  from the blocking triangle at the stop pose, oriented from the triangle toward the box.
  - On a face it is the plane normal, as approved.
  - At an edge or a vertex it is the contact's direction.

  With the plane normal at an edge contact (a ship settling on a wall's top edge), the velocity into the edge was never
  removed and grew without bound while the ship stood still. A stop pose with no separating axis gets no projection
  and no slide. This replaces the original normal guarantee (see "Normals" under Bounds); the clearance, intersection
  and tunnelling guarantees do not depend on the response normal.
- **Content frames from the bundle.** A session's content frames follow from its bundle: environment section i, in
  bundle order, is content frame i + 1, a child of the root at its origin (`content::environment_frames`). So the pack
  digest identifies the bindings, and `uc_create` and `uc_create_with_pack` install the same frames for the same
  bundle (PR 2 review r2). F3's world section will place them. *Amended by WP-F8 PR 1 (§3.4, finding r3-3):* each
  such frame takes the `GridRule` of its environment's `interior` grid (none without one), converted by the world
  grids' own function (`uc_rules::interior::grid_rule`).
- **Collide and slide.** After a block, up to two further passes run from the stop pose. The rest of the displacement is
  projected against the response normals (and any intersected planes), with no turn. Each pass has its own classes and
  commit check, and starts from a pose that met the previous pass's floors. Without it, a ship flying along a deck while
  pressing gently into it was blocked at its first interval every tick: its speed was kept but it never advanced.

### Scope as approved (before the design)

**In F4** (F0: generic anti-tunnelling):
- a ship's hull against static environment geometry in its own parent frame;
- environment sections attached to content frames (derived from the bundle in PR 2; F3 places them; tests set them).

**Translation.** A swept hull box (`contact::hull_box` of the vehicle section), at the tick's start orientation, against
the environment's hull, deck and grid layers, with apertures in their current state (PR 2 extends `contact.rs`, which
today sweeps the deck layer only).

**Rotation.** Must be covered conservatively, including a ship turning in place with no translation, and with the hull
box's centre offset from the pivot. `contact::sweep_hull` today sweeps a box at fixed orientation against the deck
layer only, so PR 2 extends it.

**Response.**
- The position stops at the first contact along the sweep less a **declared clearance of 1 mm**. This is a game rule,
  separate from the contact gate's 2 mm verification tolerance.
- The velocity component into the hit normal becomes zero; the tangential component is kept.
- The first hit is ordered by distance, then object index, then triangle index.
- A ship already overlapping may only move out (motion into the overlap is removed).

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

## Amendments from WP-F6 PR 2 (restore validation, `uc-rules` `world.rs`)

WP-F6 §8.2 and §15 add four checks to every restore, each preserving closure under stepping:
- a ship whose pilot epoch is 0 has holder 0 (no `UC_PILOT` has applied, so no holder);
- **every live ship's** membership epoch equals its own frame's epoch (both start at 1 and every reframe and F5
  crossing advances both);
- a latched demand's remaining hold `expires.saturating_sub(K) ≤ HOLD_MAX` (600 ticks); an expired latch stays valid;
- a present latch has a non-zero pilot and `1 ≤ latch.epoch ≤ ship.pilot.epoch`, so a latch never gains authority at a
  later handoff that did not issue it.

`World::restore` takes the checkpoint's tick `K` for these checks and WP-F6's quantum checks.

## Register (§4)

- **Motion lattice:** acceleration 1 µm/s², velocity 1/60 µm/s, position 1/3,600 µm. Replaces 1 mm/s and F1's
  sixtieths of a millimetre, with the creep evidence.
- **Orientation:** an `i32` quaternion scaled by 2³⁰, canonical sign, unit within 2⁶⁰ ± 2³⁴.
- **Angular rate:** 1/60 µdeg/s (the w-unit); angular acceleration 1 µdeg/s².
- **Rounding:** the table of §2, which lists every operation that rounds.
- **Demand hold:** at most 600 ticks.
- **Contact (PR 2):** clearance C = 1 mm (declared); evaluation bound Q = 2 mm; sample spacing 100 mm, at most 256
  samples, curvature target 0.05 mm; far bound D = 2²⁴ mm; at most two slide passes; hull boxes admitted up to
  ‖c‖ + 3‖h‖ ≤ 2²⁸ mm. Layers `Hull` and `Deck`; apertures at their pack's initial state until F7 and F8.
- **Declared rules:** the boost box, carried children (no inertial terms inside a ship frame), the rotating-link bound (`‖Ω‖ ≤ 2⁴⁰`, and since WP-F5 `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²` in place of F4's `‖d‖ ≤ 2⁵²`).
- **Reference-model parameters:** each one cited to a record field or to an F2 §3 declared rule.

## Not in F4

- Gravity, atmosphere and aerodynamics values (F5).
- Quantum travel (F6).
- Landing rules and ship-against-ship contact (F7).
- Input and presentation (F9).
- The flight-control fence inside canonical grants (Phase 2).
- Our own atmospheric model (after Phase 1, D21).
