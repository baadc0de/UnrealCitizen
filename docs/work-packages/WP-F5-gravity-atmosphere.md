# WP-F5 — Gravity, atmosphere and the reference model's aerodynamics

Phase 1, wave 2 (`docs/work-packages/WP-F0-phase1-plan.md`, row F5 and "Flight-model seam"). F1 gave the registry and
the tick dispatch, F2 the flight section with its aero surfaces, F3 the world section (bodies, grids, the gravity-source
walk) and F4 the seam, the motion lattice and rotating ship frames. F5 lands:
- the **environment sample** (stage 2): gravity and the atmosphere's state at an entity's pose, offered to the flight
  model through F4's `Environment` type;
- **the body frame's spin**: Hurston's frame turning with the tick, and rule-generated frame transitions into and out of
  a body's grid;
- **the reference model's aerodynamics**: drag and lift from F2's aero surfaces, in their own file behind the seam.

F5 owns `crates/uc-rules/src/environment.rs` and `crates/uc-rules/src/flight/aero.rs`. It touches the seam only
through the environment-sample type (F0, wave 2). The reference model is replaceable (D21): its aerodynamics verify the
rules, and are not a fidelity target. The environment (gravity, spin, atmosphere) outlives the reference model: our own
atmospheric model will read the same sample.

**Acceptance (F0, row F5).** "Free fall and terminal speed match the declared laws; a body-fixed pad returns to its pose
after one rotation; each frame crossing committed once in the corpus." The seam's exit checks that need F5 run again
with the substitute model (F0, "F4's exit test for the seam").

Sources: F3's world section and its amendments (`WP-F3-world-pack.md` §2, §5, "Amendments"), `docs/pu/planet-data.md`
(N7), `docs/pu/data-inventory.md` (N3 §1 "Atmosphere and aerodynamics"), the flight section (`uc-pack/src/flight.rs`),
the code at `2c2105c`. Build: LIVE `4.10.201.48085`.

**Pending the client investigation.** Four items are not decided in this draft: the gravity law with altitude (§3.2),
the atmosphere's density model (§4.2), the body's rotation sense and epoch (§2.2) and the aerodynamics formula with the
aero-surface rotation order (§5.2). A read-only investigation of the client is answering them. Each is marked
**pending the client investigation (sourced if found, declared otherwise)**. When its result is folded in, it is cited
as `StarCitizen.exe 4.10.201.48085 sub_<addr>` (never its code) and becomes **Sourced**. Otherwise it becomes
**Declared**, with its reason and a register row (F0 decision 2). This brief fixes everything around them: the contract
each result must meet, its integer form and bounds, where it enters the tick, and the tests that consume it.

## Deliverables, in order

1. **PR 1 — the body frame and gravity.** The environment sample's stage-2 snapshot; gravity from every source of
   F3 §5.3, with the body law; the spinning body frame and its link algebra; grid crossings at stage 6; the hold and
   capability query under gravity; the publication of spinning frames; the corpus. Acceptance: the pad returns to its
   pose after one rotation, crossings committed once, hover within the lattice, both targets equal.
2. **PR 2 — atmosphere and aerodynamics.** The density model and the atmosphere boundary; `flight/aero.rs`; drag and
   lift folded into the reference model's step; the substitute model's use of the sample; world schema 2 if the
   adopted density model reads fields that are raw today (§4.3). Acceptance: free fall and terminal speed match the
   laws, the aero cases, the seam's exits, both targets equal.

PR 1 can start on everything except §3.2's law; PR 2 on everything except §4.2 and §5.2. Neither PR merges with a
pending item open.

## 1. What exists (from the code)

- **The seam** (`flight/mod.rs`). `Environment { gravity: [i64; 3] µm/s², in_atmosphere, density: i64 mg/m³, wind:
  [i64; 3] v-units }`, in the parent frame, `Default` (all zero) in F4. `Rules::step` builds it as
  `Environment::default()` at stage 2 (`lib.rs:121`).
- **The reference model** (`flight/reference.rs`). The controller asks `dv = clamp(t − u − g_b, −a⁻, +a⁺)` per body
  axis. It returns `Linear::Hold` when every `|t − u| ≤ 1` and the exact gravity test passes
  (`rotation::compensation_in_box`). The integrator adds `R dv` (row 7) and the parent gravity, exactly. No aero.
- **The gravity source** (`World::gravity_source`, `world.rs:482`). F3 §5.3's walk returns `Body { frame,
  surface_um_s2 }`, `Grid { frame, gravity_um_s2 }`, `Zero` or `OutOfRange`. Nothing calls it in a tick yet.
- **Content frames** (`content.rs`) are static rigid transforms. A body frame's `GridRule` carries only its surface
  gravity. The body's period, phase, spin axis, decay altitude, terrain radius and atmosphere are in the world section
  (`uc_pack::world::Body`) and do not reach the rules.
- **Hurston, as the world section holds it** (`out/f3/phase1-bundle.pack`, `scviewer pack-json --part world`): frame 2,
  identity orientation in the star frame, 1.285 × 10¹⁶ µm out; grid `Sphere` 2,000 km, **Declared**, zero vector,
  `inheritGravity` false; terrain radius 1,000 km; surface gravity −9,810,000 µm/s² (raw `-9.81000042`, unit
  **Declared**); decay altitude 10,000 m (unit **Declared**; the client's field label is "Gravity Decay Start
  (Altitude)", `sub_140639170`); pressure 91,192 Pa (`Atmospheres`, **Declared**); rotation period 8,928,000 ms (unit
  **Sourced**, `sub_1406878d0`); phase at epoch `DeclaredConstant` 0; spin axis (0, 0, 10⁶) ppm. Temperature, humidity,
  the five gases and the optical `AtmoHeight` and `HeightScale` are `Recorded` raw values, addressed only by their path
  text.
- **Hurston's quantum destination** (F3 §2): arrival radius 1,050 km, obstruction radius 1,008.9 km. A quantum arrival
  therefore ends inside Hurston's grid.
- **The hangars' grids.** The Lorville XL top hangar (frame 4, a child of the city, which is a child of Hurston) and Green
  Glade's large hangar (frame 7) carry `WholeFrame` grids with −9.81 m/s² along their own −Z, not inheriting.
- **Tick snapshot.** F4 §2 states that stages 2–6 read the chain as at the end of stage 1. Nothing reads another
  entity's state in stages 2–6 yet, so no snapshot exists: `World::advance` steps entities one at a time in id order.
- **Rotating links.** `Link::Ship` uses `cross_term` with `|Ω| ≤ 2⁴⁰` w-units and `|d| ≤ 2⁵²` s-units (about 1,251 km),
  checked separately (`world.rs:24`).

## 2. The body frame

### 2.1 Spin as a function of the tick, not state

A body frame's orientation in its parent at universe tick `t` is

```
q(t) = q_epoch ⊗ spin(a, θ(t))
```

- `q_epoch` is the frame's stored content orientation (F3 §6, canonical words; identity for Hurston). The registry row
  keeps it, so restore and the state hash are unchanged: no checkpoint field and no encoding version is added.
- `a` is the body's spin axis in the body frame's own coordinates: `spin_axis` (ppm, pack basis), normalised once per
  body at admission.
- `spin(a, θ)` is the rotation by `θ` about `a`. Because `spin(a, θ) a = a`, the axis is the same in the parent frame
  after `q_epoch`.
- **The phase is an exact fraction.** The rules' tick is exactly 1/60 s (F4's lattice). With the period `P` in ms, one
  revolution is `D = 60 P` sixtieths of a millisecond, and
  - `n(t) = (1,000 · t + n₀) mod D` (in `u128`), with `n₀` the epoch phase as a numerator over `D` (§2.2);
  - `θ(t) = σ · 2π · n(t) ÷ D`, with `σ = ±1` the sense in the pack basis (§2.2).

  For Hurston `D` = 535,680,000 and one revolution is exactly 535,680 ticks. In general the orientation repeats after
  `D ÷ gcd(1,000, D)` ticks (the moon's 19,836,001 ms: 59,508,003 ticks).
- **The quaternion** is computed once per body per tick, in `f64`, from the exact fraction: `h = π · n(t) ÷ D`
  (the integer `n(t)` and `D` converted to `f64`, then one multiplication and one division in that order), the
  components `(a · sin(σh), cos(σh))` with `libm`, then F4's `Quat::normalise` (row 8: half away, canonical sign) and
  `Quat::compose` with `q_epoch`. §6 proves it identical on both targets.
- **A body with period zero** (raw exactly zero, F3 §2) does not spin: `q(t) = q_epoch`, a static link as today.

Because `q(t)` depends only on content and the tick, a body's spin adds nothing to the state, the checkpoint or the
corpus encoding. Everything that reads a body link reads it at a stated tick (§2.4).

### 2.2 Sense and epoch — **pending the client investigation (sourced if found, declared otherwise)**

The data gives the period's magnitude (2.48 h) and the axis, (0, 0, 1) in the body's Cry frame. It does not give the
sense of rotation or the phase at universe tick 0; F3 stored the phase as `DeclaredConstant` 0. The investigation
delivers:
- **the sense in the Cry basis** (right-handed about `planetAxis`, or left-handed);
- **the epoch**: what the client's phase is a function of (a server time, a universe epoch), and its phase at that
  epoch, so that F5 states what "universe tick 0" corresponds to.

**What is already decided: the reflection.** `K` is a reflection (det −1, F3 §1). For any rotation by `θ` about `a` in
the Cry basis, `K R_a(θ) K⁻¹ = R_{Ka}(−θ)`, because `K(a × v) = −(Ka × Kv)` for an improper `K`. So whatever the Cry
sense turns out to be, the pack-basis rotation is about `K a` with the **opposite** sign: `σ_pack = −σ_Cry`. This is
F3's "risk for F5: the spin sense", resolved as algebra. A unit test checks it against F3's quaternion map (Cry `(w, x,
y, z)` → pack `(w, −y, −x, −z)`): a Cry rotation about +Z by `θ` is a pack rotation about +Z by `−θ`.

**What the result must fit.** The sense is one sign per body. The epoch becomes `n₀`, an exact numerator over `D`: a phase in
µdeg converts as `n₀ = φ₀ · D ÷ 360 × 10⁶`, and when that is not an integer the fraction's denominator becomes
`D × 360 × 10⁶` (below 2⁶³ for any admitted period). The `Interpreted` field `rotation_phase_at_epoch` keeps its
provenance. If the result needs a field the world section lacks, it is added in world schema 2 (§4.3).

### 2.3 Inside the body frame: carried, no inertial terms (declared)

An entity in a spinning body frame, or in any frame below it (the city, the hangar), moves in the body's coordinates.
No centrifugal or Coriolis term acts on it. The air co-rotates with the body (wind is zero in the body frame, §4.4).
- This extends F4's declared rule for ship frames ("carried children") to body frames, and agrees with a game whose
  planetary grids carry their contents.
- **What it leaves out, for Hurston:** the centrifugal acceleration at the reference sphere is `Ω² R` = 0.495 m/s²
  (5.0 % of g), the Coriolis term at 200 m/s is `2Ωv` = 0.28 m/s². Register row.
- The rotating-frame terms apply only when an entity changes frame, through the link algebra below, as in F4.

### 2.4 The body link

`World::link(frame, tick)` gains a `Link::Spin { t, q, m, omega }` for a spinning body frame:
- `t` is the frame's translation, `q = q(tick)`, `m = q.matrix()` (row 5).
- `omega` is the body's angular velocity **in the parent frame**, in w-units: `σ · (2.16 × 10¹³ ÷ P_ms) · (R_epoch a)`,
  rounded half away per component once per body at admission (row F5-5). For Hurston the magnitude is 2,419,354.8,
  rounded to 2,419,355 w-units (about 0.04032 °/s; 7.0377 × 10⁻⁴ rad/s).
- **Up and down** are F4's `Link::Ship` equations with the body's `t`, `m`, `q` and `omega` and zero translation
  velocity: `r' = t + R r`, `u' = R u + Ω × (R r)`, `Q' = q ⊗ Q`, and the body rates of an entity changing frame gain
  `Q⁻¹ R⁻¹ Ω`, exactly as for a ship link (F4 §2, row 9).
- **Which tick.** Stage 1 commands at tick `t` and the stage-2 walk use `q(t)`. Stage 6 (§2.5) commits the state the
  next tick starts from, so it uses `q(t + 1)`. Publications at tick `t` publish `q(t)` (§2.6).
- **The rotating-link bound, re-registered.** F4 bounds a rotating link by `|Ω| ≤ 2⁴⁰` and `|d| ≤ 2⁵²` separately
  (about 1,251 km). Hurston's grid reaches 2,000 km (7.2 × 10¹⁵ s-units, above 2⁵²), and a ship must be able to leave it.
  What the arithmetic needs is the product: `cross_term` multiplies `Ω × d` (below 2⁹² when both bounds hold) by the
  constant 22,358,085 (below 2²⁵), keeping each product below 2¹¹⁷. So F5 replaces the two bounds by **`‖Ω‖ · ‖d‖ ≤ 2⁹²`
  with `|Ω| ≤ 2⁴⁰`** (Euclidean, checked in `i128` squares as `sq_norm_within` does), for ship and body links alike.
  Every link F4 admitted stays admitted. Hurston at 2,000 km uses 2⁷³·⁹ of it.
- **Error of a body-link reframe.**
  - Position: F4's recurrence. One direction at 2,000 km is at most `3 · 2⁻³¹ · 7.2 × 10¹⁵ + √3/2` s-units, about
    2.8 mm.
  - Velocity: besides F4's terms, the rounded `omega` (relative 6.6 × 10⁻⁸ for Hurston) and the cross constant (below
    2⁻²⁴). At 2,000 km, where `Ωr` = 1,407.5 m/s, that is about 0.18 mm/s, once per crossing. A unit test evaluates
    the bound per case.
- **Admission.** A spinning body's grid radius is at most 2⁴⁸ µm (281,475 km). Its one-way reframe error is then below
  0.39 m, inside the crossing margin of §2.5. Its period is positive and at most 2⁵³ ms (F3's range). Sibling body grids
  in one parent must be disjoint: `|c₁ − c₂| > r₁ + r₂` is checked exactly, per axis first, then in `i128` squares, as
  F3 §5.3 contains a point. Content outside these is refused at session creation.

### 2.5 Grid crossings (stage 6, rule-generated)

Gravity follows frame membership (F3 §5.3): a ship in the star frame inside Hurston's grid sphere would walk up past the
star and get no gravity. So a body's grid decides membership, at stage 6, for every entity kind:
- **Entry.** An entity whose frame is the parent of a body frame `B` enters `B` when its position, carried down `B`'s
  link at `q(t + 1)`, lies in `B`'s grid sphere (closed, F3 §5.3's containment). The test's carried position is the
  reframe's result, computed once, so an entity that enters is inside `B` by the same arithmetic.
- **Exit.** An entity in `B` leaves to `B`'s parent when its position is outside the sphere by more than
  **h = 1 m (declared)**: `|p| > r + h`, decided exactly in `i128` squares.
  - The margin exceeds the round trip's error bound for any admitted grid (2 × 0.39 m at the 2⁴⁸ µm cap; 5.6 mm for
    Hurston), so an exit can never be followed by a re-entry without the entity moving inward by at least
    `h − 2ε`. No crossing chatters.
  - Inside the band `r < |p| ≤ r + h` the entity is still in `B` but outside its grid, so §5.3's row 2 already gives it
    the parent's source. Gravity therefore depends on position alone, not on the membership history.
- **One level per tick, bodies only.** Each tick tests one entry or one exit per entity: entry into a child body of the
  entity's frame, or exit from the body frame it is in. Lagrange-point, station and interior grids are not crossed by
  this rule; quantum arrival is F6's.
- **Commit.** Each crossing is an ordinary reframe (F1, F4's `carry`): the membership epoch increments, a ship's own
  frame follows with its epoch, and a reframe that would leave the admitted range is not committed (the entity stays in
  its frame, and the next tick tests again). A crossing is visible in the publication as the entity's frame and
  membership epoch; F5 adds no event record. F6 and F9 may add one.
- **Order.** Stage 6 runs in `World::advance` after every entity has completed stages 2–5. Each test reads only the
  entity's own state and content frames at tick `t + 1`, never another entity's, so the result does not depend on
  entity ids. Crossings are applied in persistent-id order.

### 2.6 Publication of a spinning frame

`UcFrame.orientation` of a spinning content frame is `q(t)` at the publication's tick. The layout is unchanged.
`UC_CAP_ENVIRONMENT` (16,384) tells a caller that content frames may turn between publications and that stage 6 may
reframe entities. The game places the body from each publication (F9). The RPC snapshot and `uc-bot` print it.

## 3. Gravity

### 3.1 The sample, from a stage-1 snapshot

- **When.** `World::advance` computes every entity's environment sample first, from the state at the end of stage 1,
  then steps each entity with its sample. That is the stage-1 snapshot F4 §2 requires: a passenger in a carrier ship
  rotates its gravity by the carrier's stage-1 orientation, whichever steps first.
- **How it reaches the model.** `Rules<M>::CoreInput` becomes the environment sample. It is derived from state and
  content, never logged: replay recomputes it. `Rules::step` reads its single input at stage 2 instead of
  `Environment::default()`.
- **For callers.** `World::environment(entity, tick)` returns the same sample, so F7's rules and the bots ask the same
  question (`World::capabilities` takes it).
- **For every entity kind.** The sample is computed for ships and bodies. In F5 only ships consume it, through their
  model. Bodies (avatars) keep moving by their velocity alone; the capsule motor (F8) consumes the sample.

**From the source to a vector in the entity's frame:**

| Source (F3 §5.3) | Vector in the source frame | Carried to the entity's frame |
|---|---|---|
| `Body { frame }` | the body law (§3.2) at the walk's position in the body frame, toward the body's centre | rotated down each link from the body frame to the entity's frame with `rotate_t` (row F5-4), through content, spinning and ship links alike; no translation, no ω term |
| `Grid { frame, gravity_um_s2 }` | the authored vector, in that frame's coordinates (the hangars' −9.81 m/s² Z) | the same |
| `Zero` | zero | — |
| `OutOfRange` | zero, and the atmosphere is vacuum | — |

`OutOfRange` arises only when the walk leaves the admitted range at an ancestor. With no command to refuse at stage 2,
the sample is the vacuum, deterministically; the stage-6 crossing is not tested for that entity on that tick. Tested.

### 3.2 The body law — **pending the client investigation (sourced if found, declared otherwise)**

The magnitude of a body's gravity as a function of the distance `r` from its centre is not settled.
`fGravityDecayAltitude`'s meaning (N7: unresolved) is the open part. The investigation delivers the law that the client
applies above, and below, the decay altitude. The evidence so far:
- The client's own field label is "Gravity Decay Start (Altitude)" (`StarCitizen.exe 4.10.201.48085 sub_140639170`,
  the ALE serializer), which F3 recorded as "decay *starts* at that altitude".
- The client registers `g_PlanetEnableGravityFalloff`, "Enable/Disable planet gravity falloff", default 1
  (`sub_1426ec3f0`); its consumer has not been traced.
- The datum for "altitude" (the reference sphere `fPlanetTerrainRadius` or the terrain) is part of the answer.

**What the result must fit.**
- **A function of `r` alone**, given the body's recorded values (surface gravity, decay altitude, terrain radius, grid
  radius), radial toward the centre (unless the investigation shows a different direction rule), computed in exact
  integers: the walk's position rounded half away from s-units to µm (row F5-1); `r² = Σ pᵢ²` in `i128`; magnitude
  comparisons on squares; a magnitude in µm/s² rounded half away once; the vector `round(−g(r) · pᵢ ÷ r̂)` with
  `r̂ = ⌊√r²⌋` (rows F5-2, F5-3). For `r̂ ≥ |g|` µm (Hurston: beyond 9.81 m from the centre) each component is within
  1 µm/s² of the exact radial vector. At the centre itself the vector is zero.
- **Bounds.** Body content is admitted with `|g₀| ≤ 2³⁰` µm/s² and every radius the law uses at most 2⁴⁸ µm, so every
  product stays below 2¹²⁶. A law needing a transcendental function follows §6's `f64` contract.
- **Sign.** A negative raw surface gravity (Hurston's `-9.81000042`) is attraction. A positive raw value is refused at
  admission until the investigation says what it means.
- **Provenance.** Sourced (cited) if the client's law is found; Declared otherwise, with the rejected alternatives and
  a register row.

**What it affects** (for the investigation's report; no choice is made here):
- **F7, touchdown.** Lorville's pivot is 856–866 m above the reference sphere (N7). If gravity is constant up to the
  decay altitude (10 km), the approach and touchdown see exactly `g₀`. Under a law that decays from the surface, they
  see about 0.17 % less at Lorville's altitude.
- **F6, the quantum arrival** at 1,050 km from the centre (50 km altitude) inside the grid: the law sets the gravity a
  ship meets when it drops out of quantum, and so the hover margin of every route ship there.
- **The grid edge** at 2,000 km: any law that is not zero there gives a step to zero when a ship leaves the grid (§5.3
  row 2). The investigation reports whether the client fades to the edge.

### 3.3 Hover and the hold under gravity

F4's control law already holds exactly when the ship can bear gravity in its current orientation (the exact gravity
test). F5 changes nothing in it for gravity alone; it adds the aero term in PR 2 (§5.3). With F5's gravity:
- every route ship hovers on Hurston and in the hangars at identity orientation (+Z limits 75.70, 44.24 and 66.94 m/s²
  for the Golem, C2 and Gladius, F2 §3, against 9.81);
- `hover` and `hover_if_turned` answer from the thrust records;
- during a hold the actuation summary reports the compensating thrust (F4 §4).

## 4. The atmosphere

### 4.1 Which atmosphere an entity is in (decided)

- The sample's atmosphere is that of the **nearest body frame among the entity's ancestors**, whatever grids or
  interiors lie between: the Lorville XL top hangar, open to the sky, is in Hurston's atmosphere.
- An entity with no body ancestor (Green Glade, its hangar, L1, the star) is in **vacuum** for flight. Pressurised
  rooms and their life-support atmospheres are not aerodynamics and stay out of F5.
- The altitude is taken in the body frame from the walk's position. Its datum is the density model's (§4.2).

### 4.2 Density and the boundary — **pending the client investigation (sourced if found, declared otherwise)**

N7: no physical density-versus-altitude rule was established; the optical `AtmoHeight` (80 km) and Rayleigh
`HeightScale` (10 km) are not aerodynamic evidence. The investigation delivers how the client gets air density at an
altitude, and where its atmosphere ends (the `in_atmosphere` boundary), with the records each reads.

**What the result must fit.**
- **Output:** `density` in mg/m³ (`i64`, ≥ 0), `in_atmosphere` (bool). Zero density with `in_atmosphere` false above
  the boundary.
- **Inputs:** only the body's recorded fields, read as typed values (§4.3), and the altitude from the walk.
- **Arithmetic:** exact integers where the law allows; otherwise §6's `f64` contract, with one final half-away
  rounding to mg/m³ (row F5-10) and witness vectors at the datum, the boundary, one quantum either side of it, and below
  the datum.
- **Recorded values available:** surface pressure 91,192 Pa (`Atmospheres`, Declared, F3 §5.2); temperature
  (raw 323.15); humidity (0.6); composition: nitrogen 78, oxygen 21, carbon dioxide 0.08, carbon monoxide 0.7, sulphur
  dioxide 0.02 parts (raw `F32`s); `AtmoHeight` 80, Rayleigh 10 and Mie 2 `HeightScale` (kilometres, `sub_1406863d0`).
  None of the gas records carries a molar mass (`GasParams.Nitrogen` holds only display fields); a law that needs one
  brings a physical table keyed by the gas record's GUID, never by its name, as a declared register row.
- **Provenance:** Sourced if found; Declared otherwise, with its alternatives and a register row.

### 4.3 Typed atmosphere fields (world schema 2, if needed)

Today temperature, composition and the optical heights reach the rules only as `Recorded { path, raw }`. A rule cannot
pick one out without matching its path text, and a gas cannot be identified without its record name: both are
branching on names. So if the adopted model reads any of them, PR 2 adds **world schema 2** (kind 4), a new
`(kind, schema)` pair under F2's rules:
- `Body` gains the fields the model reads, each an `Interpreted` value with its model and provenance (for example
  `temperature` with a `Kelvin` model, `atmosphere_height` with `Kilometres`), and, for a composition, a list of
  `{record_guid, parts}`;
- the extractor (`scviewer-core/src/world_pack.rs`) writes them; schema 1 stays decodable and is refused only by a
  ruleset that requires schema 2;
- the archive test, the parser fixtures and the cross-target extraction of F3 §7 cover the new fields.

If the adopted model reads only the surface pressure and the body's gravity and radius, schema 1 is enough and no
schema change is made.

### 4.4 Wind (decided)

Zero. The body pivot binds a wind map (N7), recorded and unused in Phase 1. F0's seam carries wind "if one is
declared"; none is. Register row.

### 4.5 The body's own parameters in the rules

`ContentFrame` gains `body: Option<BodyRule>` for a body frame, derived from the world section's `Body` at
`bundle_frames`: terrain radius, surface gravity, decay altitude, grid radius, spin (axis, period, phase, sense), and
the atmosphere fields the adopted models read, all as integers in their `si` units. Admission bounds (§2.4, §3.2) are
checked there. `GridRule.body_gravity_um_s2` stays as the walk's row-1 marker.

**Requirements.** A session does not require the `world` section: a bundle without one has no bodies, so its samples
come from grids alone (zero for today's toy and `c2_hangar`). F6 may add the requirement.

## 5. The reference model's aerodynamics (`flight/aero.rs`)

### 5.1 What the records give (F2's flight section, schema 1)

Per ship: `baseDragCoefficient` 1.2, `baseLiftCoefficient` 8, `dragMultiplier` 5, `liftMultiplier` 7,
`controlSurfaceMinLinSpeed` 30 m/s (all three ships), and eight aero surfaces, each with `size`, `offset` (pack frame),
`orientation` (record order), `peakLift` 1.1, `criticalAngle` 16° and `fullyStalledAngle` 20°, and its parent part.

The controller records also carry fields F2 did not extract: per surface `flatPlateSurface`, `flatPlateMultiplier`,
`minLift`, `liftLevelFlight`, `negativeAoAMultiplier` and `torqueMultiplier`; per controller the Bézier curves
(`pitchLiftCoefficient`, `pitchDragCoefficient`, `yawLiftCoefficient`, `yawDragCoefficient`, `invertedPitchLift`…),
`landingGearDragCoefficient`, `stabilityTorqueDerivative` and others (`EntityClassDefinition.Controller_Flight_DRAK_Golem`,
`…_CRUS_Starlifter`, `…_AEGS_Gladius`). If the adopted formula needs any of them, see owner question 1.

**The rotation order is not exercised on the route.** Every one of the 24 surfaces of the three ships has at most one
non-zero orientation angle:

| Orientation (record x, y, z) | Golem, C2, Gladius surfaces |
|---|---|
| (0, 0, 0) | `HorizontalFuselage`, `WingLeft`, `WingRight`, `HorizontalTail` |
| (0, 90, 0) | `VerticalFuselage`, `LeftVerticalTail`, `RightVerticalTail` |
| (90, 0, 0) | `drag` |

So any rotation order gives the same surface frame for these ships. The order still has to be fixed for content with
two angles (§5.2), and a prep test asserts this table, so a game update that adds a second angle is noticed.

### 5.2 The formula and the order — **pending the client investigation (sourced if found, declared otherwise)**

The investigation delivers:
- how the client turns a surface's records into force: which of `size`, `peakLift`, `criticalAngle`,
  `fullyStalledAngle`, the base coefficients and the multipliers enter, in what combination, and as a function of what
  angle of attack;
- the Euler-angle **rotation order** of a surface's `orientation`, and which surface axis is its normal and which
  its span (`size.x`, `size.y`).

Which record fields the formula leaves unused is listed in the module header and the register.

**What is already decided** (the structure any formula plugs into):
- **Normals through the reflection.** A surface's frame is built in the **record** basis from its angles (under the
  adopted order), and only the resulting vectors (normal, span) are mapped to the pack basis by `K`, as directions.
  Angles are never carried through the reflection, so F2's "cannot be carried through the frame's reflection" does not
  arise. Normals are stored in ppm, computed once per asset at decode (`libm` sine and cosine of the record angles,
  rounded half away; row F5-9).
- **Linear only.** The reference model is an envelope controller with no inertia (F0 decision 3). Aerodynamic forces
  change its linear velocity; their torques are not modelled (offsets and `torqueMultiplier` unused), and angular
  control stays the records' rate envelope. Our own model (D21) brings torque with its mass distribution.
- **Mass** is the root part mass F2 carries (provisional in F2 §3, so the aero cases are reported against the declared
  laws, never against game measurements).
- **Air-relative velocity.** `u_air = u − w_b`, with `u` the body-frame velocity the controller already rotates (row 6)
  and `w_b` the wind (zero). It is rounded half away to mm/s (row F5-7) and, for aerodynamics only, capped at
  2²⁴ mm/s (16.8 km/s) in magnitude by F4's never-overshooting cap. Above the cap, the force is that of the cap.
- **No density, no force.** With `density = 0` the aero term is exactly zero, so every vacuum test of F4 (R1–R7, creep,
  the corpus) is unchanged.
- **Drag never reverses the airflow.** Per tick, the drag term's component along `u_air` is clamped so that it removes
  at most `|u_air|` (declared; explicit integration of a quadratic drag can otherwise overshoot for a light, large ship
  at high speed). Lift is perpendicular to `u_air` and is not clamped.
- **Bounds.** Each surface's area at most 2³⁴ mm², at most 64 surfaces, the aero acceleration at most 2⁴⁰ µm/s² per
  component (saturated, as F4's parameters). The PR states every product's bound for the adopted formula; content that
  would exceed them is refused at admission.
- **Result:** `a_b`, the aerodynamic acceleration in the body frame, in µm/s² (row F5-8).

### 5.3 In the reference model's step

Aerodynamics is a disturbance the envelope controller compensates within its box, as it compensates gravity:
- **The control law:** `dv = clamp(e − g_b − a_b, −a⁻, +a⁺) + a_b`. The integrator adds `R dv` (row 7) and `g`,
  exactly as in F4. The seam's output is unchanged.
- **The hold:** every `|e_i| ≤ 1` and the extended exact test: `n = −Mᵀg − a_b · (q·q)` lies in
  `[−a⁻ · q·q, +a⁺ · q·q]` per axis, in `i128` (with F4's bounds and `|a_b| ≤ 2⁴⁰`, every term stays below 2¹⁰⁵). A
  ship cruising in air at its target, with thrust to spare, therefore holds exactly, as it does in vacuum.
- **Actuation:** the applied fraction includes the aero compensation.
- **Capabilities** are unchanged: at zero airspeed there is no aero force, so `hover` remains the gravity test and
  `min_flying_speed` stays zero.

### 5.4 The substitute model

It reads the same sample: gravity as today, and density through a trivial linear damping (its own declared rule,
`dv −= density × u ÷ 2³⁰`, truncated), so a test proves that the atmosphere crosses the seam to a second model. It
keeps no aerodynamics of its own.

## 6. Determinism

Everything that enters state is an exact integer, or F4's quantised arithmetic, or one of the `f64` paths below.

**Integer throughout:** gravity sources and vectors (§3), the spin phase (§2.1), crossings (§2.5), containment, the
hold test, the controller and the integrator.

**`f64` paths, and why each is identical on both canonical targets:**

| Path | When | Why it is the same bits on Windows and Linux |
|---|---|---|
| Spin quaternion from `n(t) ÷ D` (`libm` `sin`, `cos`; F4's `normalise`) | once per spinning body per tick | its inputs are integers below 2⁶⁴ converted by IEEE round-to-nearest; the operation order is fixed and written (§2.1); `+ − × ÷ √` are correctly rounded IEEE-754 binary64 on both x86-64 targets (SSE2, no x87); `libm` is pure Rust compiled from the same source; the canonical build forbids FMA contraction, `mul_add` and CPU flags (`docs/04-persistent-universe.md` §3); the result is rounded once into F4's canonical quaternion |
| Aero normals from record angles (`libm`) | once per asset at admission | as above; the output is integer ppm |
| Any pending law needing a transcendental function (§3.2, §4.2, §5.2) | per sample | it must meet the same conditions: integer inputs below 2⁵³ or rounded once on conversion, a written operation order, `libm`, one final rounding, and witness vectors |

The last row is a condition on the investigation's results. A law that cannot meet it is restated in integers.

**Witnesses** (`scripts/check_determinism.ps1`, both targets, a `uc-conformance` line each): spin quaternions at
ticks 0, 1, a quarter, half and three quarters of a revolution, `P_ticks − 1`, `P_ticks` and 2⁴⁰; gravity vectors at
the centre, on each axis, at the decay altitude and one µm either side, at the grid edge and one s-unit beyond, and at
Lorville's pivot; density at the datum, the boundary and either side of it; aero accelerations for each surface
orientation of §5.1 at five airflow directions; the crossing corpus; a free fall's final state hash.

## 7. Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound / overflow |
|---|---|---|---|---|
| F5-1 | s-units → µm for the gravity law (`÷ 3,600`) | stage 2, body source | half away | inside a grid of ≤ 2⁴⁸ µm: below 2⁴⁹ |
| F5-2 | `r̂ = ⌊√(Σ pᵢ²)⌋` | stage 2 | floor (`u128::isqrt`) | `Σ pᵢ² < 2¹⁰⁰` |
| F5-3 | gravity magnitude and component `g · pᵢ ÷ r̂` | stage 2 | half away | below 2³⁰ × 2⁴⁹ |
| F5-4 | a gravity vector rotated down a link (`rotate_t`) | stage 2, per link | half away (F4 row 6) | `|g| ≤ 2³¹` |
| F5-5 | a body's Ω in w-units | once per body | half away | `|Ω| ≤ 2⁴⁰` |
| F5-6 | the spin quaternion | once per body per tick | F4 row 8 | unit scale |
| F5-7 | air-relative velocity → mm/s, then the 2²⁴ mm/s cap | stage 3, in atmosphere | half away; cap truncates (F4 row 4) | |
| F5-8 | aerodynamic acceleration → µm/s², then the non-reversal clamp | stage 3, in atmosphere | half away; clamp per §5.2 | ≤ 2⁴⁰ per component |
| F5-9 | aero normals and spans → ppm | once per asset | half away | |
| F5-10 | density → mg/m³ | stage 2 | half away, once | ≥ 0, ≤ 2⁴⁰ |

## 8. Tests and exit checks

### PR 1

- **The pad returns** (F0 acceptance). Lorville's XL top pad, carried through hangar → city → Hurston → star at tick 0
  and at tick 535,680: bit-identical s-units and orientation. At a quarter revolution, the pad is turned by ±90° about
  `K · axis` (by the adopted sense) within F3 §6's chain bound. For random ticks, `q(t + 535,680) = q(t)` exactly; for a
  synthetic 19,836,001 ms period, after 59,508,003 ticks.
- **A body-fixed entity stays fixed.** A Golem holding in the Lorville hangar frame (grid gravity), and a body entity
  at rest in Hurston's frame, for 36,000 ticks: frame-local pose bit-identical, velocity exactly zero, while the
  star-frame position (derived through the chain at each tick) follows the rotation within the bound.
- **Hover within the lattice.** The Golem, C2 and Gladius at identity orientation above Lorville (body source) and in
  both hangars (grid source): `Hold` every tick for 36,000 ticks, zero velocity, the applied +Z fraction equal to
  `g_b ÷ a⁺_z` truncated. Edges: a synthetic +Z limit equal to `|g_b|` holds; one µm/s² less descends by exactly one
  v-unit per tick, the exact `g − a⁺`.
- **Gravity sources.** Each of F3 §5.3's test cases, now with its vector: radial and exact on the axes; zero at the
  centre; the hangar's −9.81 Z rotated into a rotated, translated ship frame equals an independent computation with
  the quantised matrices; a passenger's sample is the same whichever entity id steps first (the snapshot); `Zero`;
  `OutOfRange` gives the vacuum.
- **The body law** (once adopted): its values at the investigation's datum points, at the decay altitude and either
  side of it, at the grid edge, against an independent exact oracle (rational arithmetic), within F5-1 to F5-3.
- **Spin sense.** The reflection identity of §2.2 on random axes and angles; the adopted Cry sense gives the reflected
  pack sense.
- **Link bound.** The product bound admits every link F4 admitted (F4's tests unchanged) and a body link at 2,000 km;
  refuses `‖Ω‖‖d‖` one above 2⁹²; the velocity error of a body-link round trip within the stated bound.
- **Crossings** (F0 acceptance: "each frame crossing committed once").
  - **Model-independent** (scripted motion, a body entity): radial in through the sphere, a dwell in the 1 m band,
    out; a tangential pass along the boundary; an oscillation of ±0.5 m about `r`. Each crossing increments the
    membership epoch exactly once, the entity is never reframed twice in a row, and the corpus records the count.
  - **Flight-dependent** (the Golem, reference model): from the 1,050 km arrival radius out to 2,100 km and back: one
    exit, one entry, the velocity across each within the bound.
  - A reframe that would leave the range is not committed; checkpoint and restore in the band and across each
    crossing; swapped ids give the same result.
- **Admission.** A spinning grid above 2⁴⁸ µm, overlapping sibling body grids, a positive surface gravity and an
  out-of-range period are each refused at session creation.
- **Publication.** `UcFrame.orientation` of Hurston at two ticks differs as `q(t)`; a body without spin publishes
  its static words; `UC_CAP_ENVIRONMENT` set; the game builds and its corpus run equals `uc-bot`.
- **Seam.** The hover and crossing cases with the substitute model.
- **Corpus.** New flight-dependent cases `hover-body`, `hover-grid`, `body-spin`, `grid-crossing` (per model) and the
  model-independent `crossing`, on a synthetic world fixture (a body with a grid, a city, a hangar) committed in
  `uc-pack`'s fixtures. `scripts/check_determinism.ps1` equal on both targets.
- **Regression.** F4's data-match rows (R1–R7, synthetic in CI and real at prep), creep and contact pass unchanged:
  their environments are zero.
- **Cost.** µs per entity-tick with 1,000 ships in Hurston's frame, with gravity, on Windows and Arch, against §2.4's
  3 µs at p99, beside F4's figure.

### PR 2

- **Free fall** (F0 acceptance). A ship with the Golem's aero records and zero thrust (a synthetic flight section, so
  the controller can apply nothing), level, at rest 1 km above the datum over Hurston, falls to the datum.
  - **The oracle:** the adopted laws integrated tick by tick in exact rational arithmetic (or `f64` with a stated
    error), in the integrator's order, with no lattice.
  - **The budget, predicted before the run:** the sum of rows F5-1 to F5-10 per tick and F4's rows 6–7.
  - **Acceptance:** the velocity at every tick within the budget of the oracle; the final speed and the time to the
    datum reported beside the continuous law's closed form (reported, not gating).
- **Terminal speed** (F0 acceptance). The same ship started at the law's predicted terminal speed `v_t(h)` at a fixed
  altitude: its one-tick velocity change is within the rounding budget of zero. A long fall through a synthetic
  constant-density atmosphere converges to `v_t` within the budget and stays there for 600 ticks.
- **Drag and lift cases** (independent oracle, per surface and summed): level forward flight at 100 m/s; a 10° pitch;
  sideslip; flow normal to each surface class of §5.1; beyond the fully stalled angle; a normal's sign flipped gives
  the same force; zero density gives exactly zero; the 2²⁴ mm/s cap; the non-reversal clamp on a light synthetic ship.
- **The hold in air.** The Golem at its SCM target in level flight through Hurston's air holds exactly for 600 ticks;
  the applied +X fraction equals drag ÷ `a⁺_x`. With drag above its thrust, it slows by exactly the excess.
- **The rotation order.** The prep test asserting §5.1's table for the three ships; a synthetic two-angle surface
  follows the adopted order.
- **World schema 2** (if added): `uc-pack` round trip and refusals, the archive test, the parser fixtures on both
  targets; schema 1 still decodes.
- **Seam** (F0's exit for F5): the free fall, the hover and the substitute's damping through the same consumers,
  replayed equally on both targets, surviving restore at every boundary.
- **Corpus.** `free-fall`, `terminal`, `aero-cruise` per model; equal on both targets.
- **Cost** with aerodynamics, as in PR 1.

## 9. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| Body spin | `q(t) = q_epoch ⊗ spin(a, θ(t))`, exact phase `(1,000 t + n₀) mod 60P`, a function of content and tick (no state) | declared mechanism |
| Spin sense and epoch | per §2.2; pack sense is the reflection of the Cry sense | **pending** (sourced or declared); the reflection is algebra |
| Carried in body frames | no centrifugal or Coriolis terms inside a body frame (Hurston: 0.495 m/s², 0.28 m/s² at 200 m/s, left out) | declared |
| Rotating-link bound | `‖Ω‖ · ‖d‖ ≤ 2⁹²`, `|Ω| ≤ 2⁴⁰` (replaces F4's separate 2⁵² offset bound) | declared (re-registered from WP-F4) |
| Body admission | spinning grid ≤ 2⁴⁸ µm; sibling body grids disjoint; `|g₀| ≤ 2³⁰` µm/s², radii ≤ 2⁴⁸ µm; attraction only | declared |
| Grid crossings | stage 6, entry inside the closed sphere, exit beyond `r + 1 m`; bodies only; one level per tick | declared |
| Gravity from sources | F3 §5.3's walk; vectors rotated down each link; `OutOfRange` is vacuum | declared |
| Body gravity law | per §3.2 | **pending** (sourced or declared) |
| Atmosphere membership | the nearest body ancestor's, through grids and interiors; no body ancestor is vacuum | declared |
| Density and boundary | per §4.2 | **pending** (sourced or declared) |
| Wind | zero (the wind map recorded, unused) | declared |
| Aerodynamics formula and rotation order | per §5.2; the order unexercised on the route (§5.1) | **pending** (sourced or declared) |
| Aero structure | linear only, no torque; root mass; 2²⁴ mm/s input cap; drag never reverses the airflow; bounds of §5.2 | declared |
| Rounding | rows F5-1 to F5-10 | declared |

## 10. Owner questions

1. **Aero records beyond flight schema 1** (only if the investigation's formula needs them). F2's section carries the
   surface sizes, angles, peak lift and the base coefficients; the client's controller records also hold flat-plate
   flags, minimum lift, torque multipliers, Bézier lift and drag curves and gear drag (§5.1). Using them means flight
   schema 2 (F2's format, its extractor and archive test) and new packs for all three ships. *Recommendation:* keep the
   reference model on schema 1, with the formula's other inputs declared as simplifications, because the reference
   model is replaced (D21) and no aero row gates; extend the section only if the owner wants the reference closer to
   the client.

The four pending items (§2.2, §3.2, §4.2, §5.2) become owner questions only if the investigation leaves a choice the
data cannot make and the declared fallback would change F6's or F7's acceptance.

## 11. Out of scope

- Our own atmospheric flight model, aerodynamic torque, VTOL capability and runways (D21, after Phase 1).
- The quantum leg, including whether gravity acts in transit, and its arrival frame (F6). F5's crossing rule is ready
  for an arrival inside the grid.
- Pad spawn, approach and touchdown (F7); gravity on walking bodies and the capsule motor (F8).
- Presentation: the HUD's altitude and atmosphere readouts, effects (F9).
- Pressurised rooms, weather, turbulence and wind maps.
- Terrain-relative altitude (the coarse map is F7's for clearance).
- Events for frame crossings (F6, F9, Phase 2).

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | | | |
