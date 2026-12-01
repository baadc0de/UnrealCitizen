# WP-F5 — Gravity, atmosphere and the reference model's aerodynamics

Phase 1, wave 2 (`docs/work-packages/WP-F0-phase1-plan.md`, row F5 and "Flight-model seam"). F1 gave the registry and
the tick dispatch, F2 the flight section, F3 the world section (bodies, grids, the gravity-source walk) and F4 the seam,
the motion lattice and rotating ship frames. F5 lands:
- the **environment sample** (stage 2): gravity and the atmosphere's state at an entity's pose, offered to the flight
  model through F4's `Environment` type;
- **the body frame's spin**: Hurston's frame turning with the tick, and rule-generated frame transitions into and out of
  a body's grid;
- **the reference model's aerodynamics**: the client's lift and drag law, from data, in their own file behind the seam.

F5 owns `crates/uc-rules/src/environment.rs` and `crates/uc-rules/src/flight/aero.rs`. It touches the seam only
through the environment-sample type (F0, wave 2). The reference model is replaceable (D21): its aerodynamics verify the
rules, and are not a fidelity target. The environment (gravity, spin, atmosphere) outlives the reference model: our own
atmospheric model will read the same sample.

**Acceptance (F0, row F5).** "Free fall and terminal speed match the declared laws; a body-fixed pad returns to its pose
after one rotation; each frame crossing committed once in the corpus." The seam's exit checks that need F5 run again
with the substitute model (F0, "F4's exit test for the seam").

**Sources.**
- F3's world section and its amendments (`WP-F3-world-pack.md` §2, §5, "Amendments"); `docs/pu/planet-data.md` (N7);
  `docs/pu/data-inventory.md` (N3 §1 "Atmosphere and aerodynamics"); the flight section (`uc-pack/src/flight.rs`); the
  code at `2c2105c`. Build: LIVE `4.10.201.48085`.
- **The client's laws**, established from the client and checked at instruction level, cited as
  `StarCitizen.exe 4.10.201.48085 sub_<addr>`. The brief describes their behaviour in its own words; the implementation
  is our own. **Every value comes from data** (ALE, DataCore, P4k). The only client constants are the four engine
  constants of §4.2, each cited.

**Provenance in this brief.** An item is **Sourced** when its values come from data and its formula is the client's,
cited. It is **Declared** when F5 had to choose: the reason is given, with a register row (§9). §12 lists every
declared item.

## Deliverables, in order

1. **PR 1 — the body frame and gravity.** World schema 2 (§4.3); the environment sample's stage-1 snapshot; gravity
   from every source with the client's grid rule and falloff law (§3); the spinning body frame and its link algebra
   (§2); grid crossings at stage 6; the hold and capability query under gravity; the publication of spinning frames;
   the corpus. Acceptance: the pad returns to its pose after one rotation, crossings committed once, hover within the
   lattice, both targets equal.
   It amends F3's and F4's contracts (§13).
2. **PR 2 — atmosphere and aerodynamics.** Pressure and density (§4); flight schema 2 (§5.2); `flight/aero.rs` folded
   into the reference model's step; the substitute model's use of the sample. Acceptance: free fall and terminal speed
   match the laws, the aero cases, the seam's exits, both targets equal. It amends F0's and F2's contracts (§13).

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
- **Hurston, as the world section holds it** (`out/f3/phase1-bundle.pack`, `scviewer pack-json --part world`):
  - frame 2, identity orientation in the star frame, 1.285 × 10¹⁶ µm out;
  - grid `Sphere` 2,000 km (`fInteriorGridRadius`, **Declared** extent), zero vector, `inheritGravity` false;
  - terrain radius 1,000 km; surface gravity −9,810,000 µm/s² (raw `-9.81000042`); decay altitude 10,000 m;
  - pressure 91,192 Pa (`Atmospheres` on the raw float `0.8999999761581421`);
  - rotation period 8,928,000 ms (`HoursPerRevolution`, **Sourced**, `sub_1406878d0`); phase `DeclaredConstant` 0; spin
    axis (0, 0, 10⁶) ppm;
  - temperature (raw 323.15), humidity (0.6), five gases, and the optical `AtmoHeight` (80) and `HeightScale` (Rayleigh
    10, Mie 2) as `Recorded` raw values, addressed only by their path text.
- **Hurston's quantum destination** (F3 §2): arrival radius 1,050 km, obstruction radius 1,008.9 km. A quantum arrival
  ends inside Hurston's grid.
- **The hangars' grids.** The Lorville XL top hangar (frame 4, child of the city, child of Hurston) and Green Glade's
  large hangar (frame 7) carry `WholeFrame` grids with −9.81 m/s² along their own −Z, not inheriting.
- **Tick snapshot.** F4 §2 states that stages 2–6 read the chain as at the end of stage 1. Nothing reads another
  entity's state in stages 2–6 yet, so no snapshot exists: `World::advance` steps entities one at a time in id order.
- **Rotating links.** `Link::Ship` uses `cross_term` with `|Ω| ≤ 2⁴⁰` w-units and `|d| ≤ 2⁵²` s-units (about 1,251 km),
  checked separately (`world.rs:24`).
- **The ProceduralEntity class.** `EntityClassDefinition.ProceduralEntity` (`091a3431-4336-4724-b520-ea422ddb3382`)
  holds `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` = 0.0 (§4.2).

## 2. The body frame

### 2.1 Spin as a function of the tick, not state

**The client** (`StarCitizen.exe 4.10.201.48085 sub_14270b070`, rate set in `class_1483bd990__vf252`) turns a planet
about its entity's local +Z axis at `ω = 2π ÷ (3,600 × fRotationSpeed)` rad/s: exactly `fRotationSpeed` hours per turn.
Its angle is universe time divided by the universe time scale (`t_universeTimeScale`, 6.0), which is real time. The
rotation is `(sin(θ/2) · axis, cos(θ/2))` with `θ` increasing: right-handed about local +Z in the Cry basis. The client
stores no phase.

**In the rules**, a body frame's orientation in its parent, for the state labelled tick `t` (§2.4 "Which tick"), is

```
q(t) = q_epoch ⊗ spin(+Z, −θ(t))
```

`spin(a, φ)` is the right-handed rotation by `φ` about `a` in the pack basis; the minus sign is the reflection of the
client's sense (§2.2). This one form is used everywhere below, in the register and in the tests.

- `q_epoch` is the frame's stored content orientation (F3 §6, canonical words; identity for Hurston). The registry row
  keeps it, so restore and the state hash are unchanged: no checkpoint field and no encoding version is added.
- **The axis** is the body frame's local +Z (**Sourced**, `sub_14270b070`). `K` maps Cry +Z to pack +Z. The world
  section's `spin_axis` (the manifest's `planetAxis`) is not the axis the client uses. `Content::new` refuses a body
  whose `spin_axis` is not (0, 0, 10⁶), because then the manifest and the client would disagree, a case not yet
  understood. Hurston passes.
- **The phase is an exact fraction.** The rules' tick is exactly 1/60 s of real time (F4's lattice), which matches the
  client's real-time angle. With the period `P` in ms, one revolution is `D = 60 P` sixtieths of a millisecond:
  - `n(t) = (1,000 · t) mod D`, in `u128`;
  - `θ(t) = 2π · n(t) ÷ D`.

  For Hurston, `D` = 535,680,000 and one revolution is exactly 535,680 ticks. In general the orientation repeats after
  `D ÷ gcd(1,000, D)` ticks (the moon's 19,836,001 ms: 59,508,003 ticks).
- **The quaternion** is computed once per body per tick, in `f64`, from the exact fraction:
  1. `h = π · n(t) ÷ D`: the integers `n(t)` and `D` converted to `f64`, then one multiplication and one division, in
     that order;
  2. the components `(0, 0, −sin h, cos h)` with `libm`, which is `spin(+Z, −θ)` in F4's `(x, y, z, w)` order;
  3. F4's `Quat::normalise` (row 8: half away, canonical sign);
  4. `Quat::compose` with `q_epoch`.

  §6 proves it identical on both targets.
- **A body with period zero** (raw exactly zero, F3 §2) does not spin: `q(t) = q_epoch`, a static link as today.

Because `q(t)` depends only on content and the tick, a body's spin adds nothing to the state, the checkpoint or the
corpus encoding. Everything that reads a body link reads it at a stated tick (§2.4).

### 2.2 Sense and epoch

- **Sense: Sourced.** The client's rotation is right-handed about +Z in the Cry basis (`sub_14270b070`). `K` is a
  reflection (det −1, F3 §1). For any rotation by `θ` about `a`, `K R_a(θ) K⁻¹ = R_{Ka}(−θ)`, because
  `K(a × v) = −(Ka × Kv)` for an improper `K`. So in the pack basis the body turns by **−θ about +Z**. This resolves F3's
  "risk for F5: the spin sense". A unit test checks it against F3's quaternion map (Cry `(w, x, y, z)` → pack
  `(w, −y, −x, −z)`): the client's `(cos h, 0, 0, sin h)` becomes `(cos h, 0, 0, −sin h)`.
- **Epoch: Declared.** The client has no stored phase: its angle follows its own universe clock (a debug setting can
  fix `θ`). Our universe time is our own, so phase 0 at tick 0 is declared. F3's `rotation_phase_at_epoch`
  (`DeclaredConstant` 0) already says so. Register row.
- **A nonzero stored phase is refused.** F3's schema admits a phase from 0 to 360° (`Degrees` with a raw value).
  The client has no stored phase to source one from, so no conversion is defined: `Content::new` refuses a body
  whose `rotation_phase_at_epoch.si` is not 0. A route that needs one brings its source and its conversion.

### 2.3 Inside the body frame: carried, no inertial terms (declared)

An entity in a spinning body frame, or in any frame below it (the city, the hangar), moves in the body's coordinates.
No centrifugal or Coriolis term acts on it. The air co-rotates with the body: it is at rest in the body frame (§4.4).
In a frame that moves relative to the body (a ship frame), the air is not at rest; §4.4 carries its velocity there.
- This extends F4's declared rule for ship frames ("carried children") to body frames. The client's grids likewise
  evaluate gravity in the grid's own frame (§3.1).
- **What it leaves out, for Hurston:** the centrifugal acceleration at the reference sphere is `Ω² R` = 0.495 m/s²
  (5.0 % of g), and the Coriolis term at 200 m/s is `2Ωv` = 0.28 m/s². Register row.
- The rotating-frame terms apply only when an entity changes frame, through the link algebra below, as in F4.

### 2.4 The body link

`World::link(frame, tick)` gains a `Link::Spin { t, q, m, omega }` for a spinning body frame:
- `t` is the frame's translation, `q = q(tick)`, `m = q.matrix()` (row 5).
- `omega` is the body's angular velocity **in the parent frame**, in w-units: `−(2.16 × 10¹³ ÷ P_ms)` times `R_epoch`'s
  +Z column. It is rounded half away per component once per body at admission (row F5-5). For Hurston that is
  (0, 0, −2,419,355): 2,419,354.8 rounded, about 0.04032 °/s or 7.0377 × 10⁻⁴ rad/s.
- **Up and down** are F4's `Link::Ship` equations with the body's `t`, `m`, `q` and `omega` and zero translation
  velocity: `r' = t + R r`, `u' = R u + Ω × (R r)`, `Q' = q ⊗ Q`. An entity changing frame gains `Q⁻¹ R⁻¹ Ω` in its
  body rates, exactly as through a ship link (F4 §2, row 9).
- **Which tick: the host's convention.** `Host::step` (`crates/ucsim/src/host.rs:285-341`) takes `k` = the previous
  tick + 1, runs stage 1 with `Tick(k)`, then `World::advance(Tick(k))` (stages 2–6), then sets the host's tick to `k`
  and publishes. A checkpoint stores that tick (`checkpoint.rs`), and a restored session's next step is `k + 1`. So the
  state published as tick `k` is the state **after** tick `k`, and F5 labels it time `k`:
  - **During tick `k`,** stage 1 (commands, including reframes through a body link) and stages 2–5 (the walk, the
    sample, the air's carry, the model step) read the state labelled `k − 1`, with `q(k − 1)`.
  - **Stage 6 of tick `k`** decides and commits crossings on the state labelled `k`, with `q(k)`.
  - **The publication of tick `k`** shows `q(k)`, the same orientation stage 6 used, so every committed reframe and the
    published frame agree.
  - **A fresh session** starts at the state labelled 0 (`q(0)`), so its first tick reads `q(0)`. **A restore** at tick
    `k` resumes with tick `k + 1`, which reads `q(k)`. No orientation is stored: each follows from the tick alone.
  - The tick is the one the rules receive (`Tick` in `World::apply` and `World::advance`). The universe clock that
    supplies it across sessions is Phase 2's (persistence); F5's spin is a function of it.
- **The rotating-link bound, re-registered.** F4 bounds a rotating link by `‖Ω‖ ≤ 2⁴⁰` and `‖d‖ ≤ 2⁵²` separately
  (about 1,251 km). Hurston's grid reaches 2,000 km (7.2 × 10¹⁵ s-units, above 2⁵²), and a ship must be able to leave it.
  - **What the arithmetic needs.** `cross_term` forms `Ω_j d_k − Ω_k d_j` and multiplies it by 22,358,085 (below 2²⁵).
    With `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²`, each product `Ω_j d_k` is at most 2⁹², their difference at most 2⁹³, and its
    product with the constant below 2¹¹⁸, inside `i128`. That is F4's own budget.
  - **The bound:** F4's `‖Ω‖ ≤ 2⁴⁰` (unchanged, `sq_norm_within` on components of at most 2⁴⁰), and
    **`max |Ωᵢ| · max |dᵢ| ≤ 2⁹²`** in place of `‖d‖ ≤ 2⁵²`, for ship and body links alike.
  - **The check is exact and cannot overflow.** First F4's rate check. If `Ω = 0` the link does not rotate and has no
    cross term (no further check). Otherwise `max |Ωᵢ| ≤ 2⁴⁰`, and `d` is the difference of two admitted positions, so
    `max |dᵢ| < 2⁸⁷`: the product of the two maxima is below 2¹²⁷, one `u128` multiplication compared with 2⁹²,
    equality admitted.
  - **Why max-norms, not the Euclidean product.** The Euclidean form would need `‖Ω‖² · ‖d‖² ≤ 2¹⁸⁴`, beyond `i128`
    (review r1, finding 3). The max-norm form is what the cross product's arithmetic actually requires.
  - **Every link F4 admitted stays admitted**, because `‖Ω‖ ≤ 2⁴⁰` and `‖d‖ ≤ 2⁵²` give max-norms whose product is
    at most 2⁹². Hurston at 2,000 km uses below 2⁷⁵ of the 2⁹².
  - **The error terms** of F4's cross-term recurrence use Euclidean norms and stay as F4 states them; only the
    admission test changes.
- **Error of a body-link reframe.**
  - Position: F4's recurrence. One direction at 2,000 km is at most `3 · 2⁻³¹ · 7.2 × 10¹⁵ + √3/2` s-units, about
    2.8 mm.
  - Velocity: besides F4's terms, the rounded `omega` (relative 6.6 × 10⁻⁸ for Hurston) and the cross constant (below
    2⁻²⁴). At 2,000 km, where `Ωr` = 1,407.5 m/s, that is about 0.18 mm/s, once per crossing.
  - A unit test evaluates the bound per case.
- **Admission.** Content outside these bounds is refused at session creation:
  - a spinning body's grid radius is at most 2⁴⁸ µm (281,475 km), so its one-way reframe error `ε` is below 0.39 m,
    inside the crossing margin of §2.5;
  - its period is positive and at most 2⁵³ ms (F3's range);
  - **the combined boundary bound** (review r1, finding 5): every reframe §2.5 can ask for must pass the link bound. An
    exit happens on the first tick whose end position is beyond `r + h`, and that tick started at most `r + h` from
    the centre, so its end is at most `D_b = 3,600 (r + h) + ⌈ε⌉ + 2⁶⁴` s-units from it (in s-units, with `r` and `h`
    in µm; 2⁶⁴ exceeds any one tick's displacement, `√3 · 2⁶³` for an `i64` velocity). An entry ends inside `r`.
    Admission requires `max |Ωᵢ| · D_b ≤ 2⁹²` exactly (`u128`). Hurston: 2,419,355 × (7.2 × 10¹⁵ + 3.6 × 10⁹ + 1.4 ×
    10⁶ + 2⁶⁴) < 2⁸⁶;
  - sibling body grids in one parent are disjoint: `|c₁ − c₂| > r₁ + r₂ + 2h`, checked exactly, per axis first and then
    in `i128` squares, as F3 §5.3 contains a point (the margin keeps one body's exit band out of its sibling's sphere).
- **The one case the bound does not cover:** an entity placed in a body frame beyond `D_b` by a create or a restore
  (a command reframe there is already denied by the link bound). Its exit reframe would be refused, so it is **not
  committed**: the entity stays in the body frame, outside its grid, where the walk already gives it its parent's
  gravity source and the atmosphere is vacuum beyond the top. The exit is tested again each tick. This is the defined
  outcome; it is tested.

### 2.5 Grid crossings (stage 6, rule-generated)

Gravity follows frame membership (§3.1): a ship in the star frame inside Hurston's grid sphere would walk up past the
star and get no gravity. So a body's grid decides membership, at stage 6, for every entity kind:
- **Entry.** An entity whose frame is the parent of a body frame `B` enters `B` when its end position, carried down
  `B`'s link at `q(k)` (§2.4), lies in `B`'s grid sphere (closed; F3 §5.3's containment). The test's carried position
  is the reframe's result, computed once, so an entity that enters is inside `B` by the same arithmetic.
- **Exit.** An entity in `B` leaves to `B`'s parent when its position is outside the sphere by more than
  **h = 1 m (declared)**: `|p| > r + h`, decided exactly in `i128` squares.
  - The margin exceeds the round trip's error bound for any admitted grid: 2 × 0.39 m at the 2⁴⁸ µm cap, 5.6 mm for
    Hurston. So an exit can never be followed by a re-entry unless the entity moves inward by at least `h − 2ε`, and
    no crossing chatters.
  - Hurston's gravity is zero beyond 1,080 km (§3.2), well inside the 2,000 km grid. So the band
    `r < |p| ≤ r + h` and the crossing itself see no gravity on either side.
- **Several crossings in one tick.** Stage 6 repeats, for one entity, until nothing changes:
  1. **exits first:** while the entity's frame is a body frame and its position is beyond `r + h`, it exits to the
     parent (a moon's frame to its planet's, then the planet's to the star's);
  2. **then entries:** while a child body of the entity's frame contains its position, it enters it. Sibling grids are
     disjoint (§2.4), so at most one child qualifies.

  An exit and a re-entry into the same body cannot both happen, since one needs `|p| > r + h` and the other `|p| ≤ r`.
  The loop is bounded by the frame depth (16, F1's limit). Each step is its own committed crossing, in that order.
- **Bodies only.** Lagrange-point, station and interior grids are not crossed by this rule; quantum arrival is F6's.
- **What is guaranteed: membership by end state** (review r1, finding 4). After stage 6 of every tick:
  - every entity's frame is the one the rules above give for its **end position** (with the exit margin's
    hysteresis);
  - every frame change stage 6 makes is exactly one committed crossing per level, and it makes one only when the end
    position's membership differs from the entity's frame.

  Crossings are decided on end positions, not on the path within a tick:
  - **A chord within one tick** (outside → through the sphere → outside, both endpoints outside) changes no membership,
    so it commits nothing. No state of the rules would differ if it were detected: the tick's gravity was sampled at
    its start, and the entity ends where it would have ended anyway. A swept test would only produce an event, and F5
    adds none.
  - **A fast entry or exit** (one tick from far outside to inside, or from inside to far beyond `r + h`) commits its
    crossing on that tick, because only the end position decides.
  - **Gravity lags by one tick at most:** an entity that enters at stage 6 of tick `k` is sampled with the body's
    gravity from tick `k + 1`. At Hurston's grid edge that gravity is zero anyway (§3.2).
  - **F6's arrival** commits its own frame change and does not rely on this rule.
- **Commit.** Each crossing is an ordinary reframe (F1, F4's `carry`):
  - the membership epoch increments, and a ship's own frame follows with its epoch;
  - an entry always passes the link bound (it ends inside `r`), and an exit passes it within `D_b` (§2.4); beyond
    `D_b`, the exit is not committed (§2.4's defined outcome);
  - a reframe that would leave the admitted range is not committed: the entity stays in its frame, and the next tick
    tests again;
  - a crossing is visible in the publication as the entity's frame and membership epoch. F5 adds no event record; F6
    and F9 may add one.
- **Order.** Stage 6 runs in `World::advance` after every entity has completed stages 2–5. Each test reads only the
  entity's own state and content frames at tick `k`, never another entity's, so the result does not depend on
  entity ids. Crossings are applied in persistent-id order.

### 2.6 Publication of a spinning frame

`UcFrame.orientation` of a spinning content frame is `q(t)` at the publication's tick. The layout is unchanged.
`UC_CAP_ENVIRONMENT` (16,384) tells a caller that content frames may turn between publications and that stage 6 may
reframe entities. The game places the body from each publication (F9). The RPC snapshot and `uc-bot` print it.

## 3. Gravity

### 3.1 The sample, from a stage-1 snapshot, and the client's grid rule

- **When.** `World::advance` computes every entity's environment sample first, from the state at the end of stage 1,
  then steps each entity with its sample. That is the stage-1 snapshot F4 §2 requires: a passenger in a carrier ship
  rotates its gravity, and receives the air's velocity (§4.4), by the carrier's stage-1 pose and motion, whichever
  steps first.
- **How it reaches the model.** `Rules<M>::CoreInput` becomes the environment sample. It is derived from state and
  content, never logged: replay recomputes it. `Rules::step` reads its single input at stage 2 instead of
  `Environment::default()`.
- **For callers.** `World::environment(entity, tick)` returns the same sample, so F7's rules and the bots ask the same
  question (`World::capabilities` takes it).
- **For every entity kind.** The sample is computed for ships and bodies. In F5 only ships consume it, through their
  model. Bodies (avatars) keep moving by their velocity alone; the capsule motor (F8) consumes the sample.

**The client's grid rule** (`StarCitizen.exe 4.10.201.48085 class_148c51ff8__vf121`, `class_148c4d120__vf3`):
- A grid's own gravity overrides its parent's.
- A grid that inherits gravity, or has no gravity of its own, takes its parent's gravity. That gravity is evaluated in
  the parent's frame and rotated into the grid's frame.
- The two are never added.

**F3 §5.3's walk, amended to it.** F5 changes `World::gravity_source` (F3's), with F3's tests updated.

| # | Frame | Condition | Result | Change from F3 |
|---|---|---|---|---|
| 1 | a body frame | inside its grid and within the body's gravity range `R_out` (§3.2) | **Body** | adds "within `R_out`" |
| 2 | a body frame | outside its grid, or beyond `R_out` | continue to the parent | adds "beyond `R_out`" |
| 3 | any other frame with a grid | outside its extent | continue to the parent | — |
| 4 | any other frame with a grid | inside; nonzero vector, `inheritGravity` false | **Grid** (that vector) | adds "not inheriting" |
| 5 | any other frame with a grid | inside; zero vector, or `inheritGravity` true | continue to the parent | was **Zero** for a zero, non-inheriting grid |
| 6 | a frame without a grid | — | continue to the parent | — |
| 7 | past the system root | — | **Zero** | — |

- **Rows 4 and 5 are Sourced** (the client's rule). No grid on the route changes outcome under them: L1 inherits a zero
  vector, and the hangars hold a nonzero vector without inheriting.
- **Rows 1 and 2 are Declared.** They treat the planet's gravity as the body grid's own gravity, and beyond `R_out`
  (where the client's planet gravity is zero) they pass to the parent, as the client does for a grid with no gravity of
  its own. On the route the parent (the star) has none, so the result is zero either way. Register row.
- **Row 7 is Declared:** the system root has no gravity (no data gives it any).
- **Not a limit: `fInteriorGridRadius`.** It is the planet frame's grid (F3's body grid), not a limit on gravity in the
  client. `Content::new` therefore requires `R_out ≤` the body grid's radius, so the walk never cuts the law short.
  Hurston: 1,080 km against 2,000 km.

**From the source to a vector in the entity's frame:**

| Source | Vector in the source frame | Carried to the entity's frame |
|---|---|---|
| `Body { frame }` | §3.2's law at the walk's position in the body frame | rotated down each link from the source frame to the entity's frame with `rotate_t` (row F5-4), through content, spinning and ship links alike; no translation, no ω term |
| `Grid { frame, gravity_um_s2 }` | the authored vector, in that frame's coordinates (the hangars' −9.81 m/s² Z) | the same |
| `Zero` | zero | — |
| `OutOfRange` | zero, and the atmosphere is vacuum | — |

`OutOfRange` arises only when the walk leaves the admitted range at an ancestor. With no command to refuse at stage 2,
the sample is the vacuum, deterministically, and the stage-6 crossing is not tested for that entity on that tick.
Tested.

### 3.2 The body law (Sourced)

**The client** (`StarCitizen.exe 4.10.201.48085 sub_142713e00` sets up the planet's area, `sub_14667f2f0` stores its
parameters, `sub_14665de20` and `class_148c4ab80__vf5` evaluate it). With every length in metres:
- `R` = `fPlanetTerrainRadius`;
- `R_out = R + 1,000 · AtmoHeight` (the ALE's `atmoParams.General.AtmoHeight`, in kilometres);
- `r₀ = R + fGravityDecayAltitude`;
- `f₀ = clamp(r₀ ÷ R_out, 0, 1)`. When the client's falloff setting `g_PlanetEnableGravityFalloff` is off, `f₀ = 1`.
  It defaults to on (`sub_1426ec3f0`), and F5 takes the default.

Along `p̂`, the unit vector from the body's centre to the point, gravity is `g(r) · p̂` with

```
g(r) = fGravity                                       for r ≤ r₁, where r₁ = f₀ · R_out = min(r₀, R_out)
g(r) = fGravity · ((R_out − r) ÷ (R_out − r₁))²       for r₁ < r ≤ R_out
g(r) = 0                                              for r > R_out
```

`fGravity` is signed: Hurston's −9.81 points inward.

- **Hurston:** full gravity (9.81 m/s²) up to 10 km above the reference sphere, falling as the square of the remaining
  distance to zero at 80 km. At Lorville's pivot (856–866 m, N7) it is exactly `g₀`. At the quantum arrival radius
  (1,050 km, 50 km up) it is 9.81 × (30/70)² = 1.802 m/s². It is zero from 1,080 km, far inside the grid, so leaving the
  grid at 2,000 km brings no step.
- **Units: Sourced.** The law combines `fPlanetTerrainRadius`, `fGravityDecayAltitude` and `AtmoHeight` × 1,000 as
  metres and returns `fGravity` as an acceleration. That settles F3's declared units: m/s² and m. The `si` values are
  unchanged; their provenance becomes Sourced with this citation (§4.3).
- **The client's near-centre test: Declared, not reproduced.** The client also compares `|d|²` with half the area's box
  height, which mixes units. That test can only matter within about `√R_out` metres of the centre (about 1,039 m for
  Hurston, 999 km below the terrain). F5 leaves it out. Register row.

**The radii, checked** (at admission, in `i64` µm): `r₀ = R + decay altitude` and `R_out = R + atmosphere height`,
each by `checked_add` (an overflow refuses the content) before any clamp; then `r₁ = min(r₀, R_out)`. `R > 0`, the
decay altitude and the atmosphere height `≥ 0` (F3's ranges and §4.3's). When `r₁ = R_out` the falloff branch is
empty, so `R_out − r₁` is never a divisor at zero.

**Integer form** (no `f64`; rows F5-1 to F5-3):
1. The walk's position in the body frame, rounded half away from s-units to µm: `pᵢ`.
2. `r² = Σ pᵢ²` in `i128`.
3. The region is decided on squares, exactly: `r² ≤ r₁²`, `r² ≤ R_out²`.
4. `r̂ = ⌊√r²⌋` (`u128::isqrt`).
5. The magnitude: `g₀` in the first region; `round(g₀ · (R_out − r̂)² ÷ (R_out − r₁)²)` in the second; 0 beyond. At the
   boundary `r̂ = r₁`, the second formula gives exactly `g₀`, so the law is continuous in the integers too.
6. Each component: `round(g · pᵢ ÷ r̂)`, half away. It is zero at `r̂ = 0`.

All in µm and µm/s², from the `si` values. Within 1 µm/s² of the exact law whenever `r̂ ≥ |g₀|` µm (beyond 9.81 m of
Hurston's centre).

**Bounds** (admission): `|g₀| ≤ 2³⁰` µm/s² and `R_out ≤ 2⁴⁸` µm, so `g₀ · (R_out − r̂)² < 2¹²⁶`.

**What it settles downstream.**
- **F7:** touchdown and the whole Lorville approach are below 10 km, so they see exactly `g₀`.
- **F6:** a ship dropping out of quantum at 1,050 km meets 1.802 m/s², which every route ship bears in any orientation:
  its smallest thrust limit is the C2's backward 5.73 m/s².

### 3.3 Hover and the hold under gravity

F4's control law already holds exactly when the ship can bear gravity in its current orientation (the exact gravity
test). F5 changes nothing in it for gravity alone; PR 2 adds the aero term (§5.4). With F5's gravity:
- every route ship hovers on Hurston and in the hangars at identity orientation: the +Z limits are 75.70 (Golem),
  44.24 (C2) and 66.94 (Gladius) m/s², F2 §3, against 9.81;
- `hover` and `hover_if_turned` answer from the thrust records;
- during a hold the actuation summary reports the compensating thrust (F4 §4).

## 4. The atmosphere

### 4.1 Which atmosphere an entity is in (Declared)

- The sample's atmosphere is that of the **nearest body frame among the entity's ancestors**, whatever grids or
  interiors lie between. The Lorville XL top hangar, open to the sky, is in Hurston's atmosphere.
- An entity with no body ancestor (Green Glade, its hangar, L1, the star) is in **vacuum** for flight. Pressurised
  rooms and their life-support atmospheres are not aerodynamics, and stay out of F5.
- The altitude is the client's (§4.2), from the walk's position in the body frame.

Register row.

### 4.2 Pressure and density

**The client's pressure profile** (`StarCitizen.exe 4.10.201.48085 sub_142674580`, called from
`class_1483bd990__vf4_off72`, its parameters set in `class_1483bd990__vf254`):
- **The altitude** is `h = max(0, |p − C| − R − offset)`. The offset is a planet field clamped to ±12 km and applied
  only under a flag (`sub_1426744e0`). No data source for it was found, so **the offset is declared 0**. Register row.
- **The top** of the atmosphere is `top = 1,000 · AtmoHeight` m (Hurston 80 km).
- **The surface pressure** `p₀` is the atmosphere state template's pressure in atmospheres (Hurston 0.9).
- **The scale height** is `H = top ÷ ln(p₀ ÷ 10⁻⁴)`: the pressure falls to 10⁻⁴ atm at the top. Hurston:
  80,000 ÷ ln 9,000 = 8,786.40 m.
- **The factor** is `e + (p₀ · lin − e) · t`, with `e = exp(−h ÷ H)` and `lin = max(0, 1 − h ÷ top)`.
- **`t`** is `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` (DataCore). The value is data; that
  the client's factor reads this field is inferred from the field's offset in its parameters, and a console setting can
  override it. The `EntityClassDefinition.ProceduralEntity` class holds **0.0**. The extractor also reads Hurston's
  pivot for an instance override of that component, and records which value applies and where it came from (§4.3).
- **The caller** multiplies an incoming pressure value by this factor. That value's source was not found statically.

**Admitted only where the client's law is resolved: `t = 0`** (review r1, finding 8). With a nonzero `t` the formula
is ambiguous: its exponential term lacks `p₀`, so the result depends on the unresolved incoming value. So
`Content::new` **refuses a body whose `t` is not 0**, until the incoming value is traced. With `t = 0` the factor is
`e`, and F5 adopts

```
p(h) = p₀ · exp(−h ÷ H)      (atm), for h ≤ top
```

- **Declared, narrowly:** the incoming value is the state template's pressure `p₀`. That is the only reading that gives
  the template's pressure at the surface, and it reaches exactly 10⁻⁴ atm at the top, the level `H` is defined for.
- **What it would change:** if the incoming value turned out to be another quantity, every density in this brief would
  scale by its ratio to `p₀`. The register row names this trigger.
- **The general formula, rejected for now:** `p₀ · ((1 − t) e + t · lin)`, which keeps `p₀` at the surface for any
  `t`, is a plausible rule but not the client's established one. It is recorded as the candidate if a route body needs
  a nonzero `t`.

Register row.

**The boundary: Declared.** `in_atmosphere` is `h ≤ top`. Above the top, density is zero. The exponential term would
continue above it (10⁻⁴ atm at the top: 109 mg/m³ on Hurston), but the client's atmosphere and its gravity both end
there (`R_out`). Register row.

**Density: Sourced** (`sub_143e71390`):

```
ρ = p[atm] · 101,325 ÷ (287.058 · T_base)
```

- `T_base` is the state template's base temperature (Hurston 323.15 K).
- Composition and humidity do not enter; they stay recorded and unused.
- The speed of sound, `c = √(1.4 · p_atm · 101,325 ÷ ρ)` m/s with `ρ` in kg/m³, which equals `√(1.4 · 287.058 ·
  T_base)` (`sub_1447e7630`), is not used by the reference model's law (§5.3). It is listed so a later model has it.
  Hurston: 360.4 m/s at every altitude (the atmosphere is isothermal).
- **Hurston:** 0.98307 kg/m³ at the datum, 0.89080 at Lorville's 866 m, 0.31500 at 10 km, and 1.0923 × 10⁻⁴
  (109 mg/m³) at the top.

**Client constants** (engine constants, not game data; each cited, each a register row):

| Constant | Value | Where |
|---|---|---|
| Pressure at the atmosphere's top | 10⁻⁴ atm | `sub_142674580` |
| Pascals per atmosphere | 101,325 | `sub_143e71390` |
| Specific gas constant | 287.058 J/(kg·K) | `sub_143e71390` |
| Ratio of specific heats | 1.4 | `sub_1447e7630` |

The 101,325 also settles F3's declared pressure unit. The client converts the template's pressure as atmospheres, so
the `Atmospheres` model becomes **Sourced**, and Hurston's `si` is unchanged at 91,192 Pa.

The optical Rayleigh and Mie scale heights are not used by the client's law. They stay recorded raw (N7's warning
holds).

**Evaluation** (row F5-10; `f64` under §6's contract):
- **Once per body at admission:** `p₀` and `T_base` from their raw `F32` bits (exact in `f64`); `top` from its `si`
  in µm; then `H = top_m ÷ libm::log(p₀ ÷ 1e-4)`, and the surface density `ρ₀ = p₀ · 101,325 ÷ (287.058 · T_base)`.
  Both must be finite and positive, else the content is refused (they are, under the ranges below).
- **Per sample:**
  1. `h` from the integer µm altitude (`r̂ − R`, floored at 0; the offset is 0), converted exactly;
  2. if `h > top`: density 0, `in_atmosphere` false;
  3. otherwise `ρ = ρ₀ · libm::exp(−h ÷ H)`, rounded half away once to mg/m³, `in_atmosphere` true.

  The operation order is fixed as written.

**Which bodies have an atmosphere, and what is admitted** (review r1, finding 6). Checked at `Content::new`; a body
outside these is refused, never evaluated:

| Case | Condition | Sample |
|---|---|---|
| **Airless body** | surface pressure raw exactly zero (F3 allows it), with a positive atmosphere height | vacuum everywhere: density 0, `in_atmosphere` false; temperature and `t` not read |
| **Refused** | atmosphere height `si` 0 | the client's gravity law would end at the surface (`R_out = R`, §3.2); no route body has it, so it is refused until one does |
| **Atmosphere** | all of the rows below | §4.2's law |

| Field | Accepted model and raw | Range | Why |
|---|---|---|---|
| Surface pressure | `Atmospheres` on an `F32` raw only (the client reads atmospheres from the template's float); `Bar` and `Pascals`, which F3 allows, are refused for a body with an atmosphere | `10⁻⁴ < p₀ ≤ 1,000` atm | `ln(p₀ ÷ 10⁻⁴) > 0`; bounds the density |
| Base temperature | `Kelvin` on an `F32` raw | `1 ≤ T_base ≤ 10,000` K | no division by zero; bounds the density |
| Atmosphere height | `Kilometres` on a decimal raw | `0 < top`, and `R_out ≤ 2⁴⁸` µm (§3.2) | `H > 0` |
| `t` | `Fraction` on an `F32` raw | exactly 0 | see above |

- **The density bound.** `ρ ≤ ρ₀ ≤ 1,000 × 101,325 ÷ (287.058 × 1)` = 352,975 kg/m³ = 3.53 × 10¹¹ mg/m³, below 2⁴⁰
  (row F5-10). Hurston uses 983,072 mg/m³.
- **Finite intermediates.** `H` is finite and positive by the pressure and height ranges. `exp` of a value in
  `[−top ÷ H, 0]` = `[−ln(p₀ ÷ 10⁻⁴), 0]` lies in `[10⁻⁴ ÷ p₀, 1]`. No `f64` intermediate can be infinite or NaN.
- **Tests:** each refusal at its boundary (pressure exactly 10⁻⁴ atm and the next float above it, `T_base` 1 K and just
  below, height 0 with a nonzero pressure as an airless body, `t` the smallest positive float, `Bar` and `Pascals` on a
  body with an atmosphere), an airless body's vacuum, and the density bound at the admitted extremes.

### 4.3 World schema 2 (kind 4, PR 1)

Today the fields the laws need reach the rules only as `Recorded { path, raw }`. A rule cannot pick one without
matching its path text, which is branching on names. So PR 1 adds **world schema 2**, a new `(kind, schema)` pair under
F2's rules. `Body` gains, as `Interpreted` values with their record paths:

| Field | Model (factor) → `si` unit | Raw | Provenance |
|---|---|---|---|
| `atmosphere_height` | `Kilometres` (10⁹) → µm | ALE `atmoParams.General.AtmoHeight` (decimal) | Sourced (`sub_142713e00`, `sub_142674580`) |
| `base_temperature` | `Kelvin` (1,000) → mK | `AtmosphereStateTemplate` state temperature (`F32`) | Sourced (`sub_143e71390`) |
| `pressure_linear_falloff` | `Fraction` (10⁶) → ppm, 0 ≤ si ≤ 10⁶ (F5's rules admit only 0, §4.2) | `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` (`F32`), from the body pivot's component override when it has one, else from its entity class | value Sourced (DataCore); that the client's factor reads this field is inferred, so the note says so and the register row is Declared |

- **The override path.** The note records which source supplied `t`: the pivot entity's override (its `.entxml` path
  and component) or the class (`EntityClassDefinition.ProceduralEntity`, `091a3431-…`). The extractor finds the class
  through the pivot's own entity class, never by name.
- **Its tests:** an extractor fixture with the class value only (the note names the class); one with a pivot override
  (the override wins and the note names it); one whose override is nonzero (written by the extractor, then refused by
  `Content::new` with the body's path); and the archive test printing Hurston's source and value.

- The surface pressure, surface gravity and decay altitude keep their fields. Their provenance notes change to
  Sourced, citing §3.2 and §4.2, which re-writes the world section and its digest.
- The remaining `Recorded` values (humidity, composition, the optical heights) stay as they are, unused.
- **Writer:** the extractor (`scviewer-core/src/world_pack.rs`). Schema 1 stays decodable, and a ruleset that requires
  schema 2 refuses it.
- **Tests:** the `Interpreted` model table gains `Kilometres` and `Kelvin`. The archive test, the parser fixtures and
  F3 §7's cross-target extraction cover the new fields.

### 4.4 The air's velocity in the entity's frame (review r1, finding 2)

**No wind (Declared).** The air is at rest in the body frame. The body pivot binds a wind map (N7), recorded and unused
in Phase 1. Register row.

**Wind in the sample is the air's velocity in the entity's parent frame**, which is not zero when that frame moves
relative to the body. A ship parked in a carrier's frame while the carrier flies through the air has airspeed. So stage
2 computes, from the stage-1 snapshot:
1. the entity's position carried **up** from its parent frame `P` to its nearest body frame `B` (the walk already does
   this, link by link);
2. that point, with **zero velocity** in `B`, carried **down** from `B` to `P` with F4's link algebra (`Link::down`:
   each ship link subtracts its `v_s` and its `Ω_s × (r' − p_s)` and rotates by `R_sᵀ`; content links rotate only);
3. the resulting velocity, in v-units in `P`, is `Environment.wind`.

- **Exact where it can be:** when every link between `B` and `P` is a content link (the city, the hangar), the result
  is exactly zero, because content links below a body carry no motion.
- **Error:** F4's recurrence for a down path (rows 9, F5-12), stated per case in the tests.
- **Bounds:** the down path is F4's `carry`, with the same per-link admission (the product bound of §2.4). A carry
  that would be refused (a ship link beyond the bound) gives the **vacuum** for that entity on that tick:
  deterministic, and tested.
- **The model** uses `u_air = u − wind`, both in `P`, rotated into the body frame (row 6) (§5.3).
- **No shielding (Declared):** an entity inside a carrier's frame feels the air that flows past the carrier. Trigger:
  a ship parked in a moving carrier's hold in atmosphere. Consequence: its controller compensates that airflow's force,
  and with too little thrust it drifts in the hold. Shielding a hold is F7's or F8's decision. Register row.

### 4.5 The body's own parameters in the rules

`ContentFrame` gains `body: Option<BodyRule>` for a body frame, derived from the world section's `Body` at
`bundle_frames`:
- terrain radius, surface gravity, decay altitude, `R_out`, grid radius;
- the spin period;
- the atmosphere's raw `p₀`, `T_base` and `t`, and `H`.

All integer fields are in their `si` units. Admission bounds (§2.4, §3.1, §3.2) are checked there.
`GridRule.body_gravity_um_s2` stays as the walk's row-1 marker.

**Requirements.** A session does not require the `world` section. A bundle without one has no bodies, so its samples
come from grids alone (zero for today's toy and `c2_hangar`). A bundle **with** a world section requires schema 2. F6
may require the section itself.

## 5. The reference model's aerodynamics (`flight/aero.rs`)

### 5.1 What changed from the draft

The client's flight aerodynamics are a whole-ship law over the controller's `AerodynamicsParams`, not a sum over the
aero surfaces. Its per-surface (`AeroSurface`) evaluator was not found. So:
- the reference model follows the client's law, from data (§5.3);
- F2's aero surfaces stay in the flight section, **unused by the reference model**.

**The surfaces' rotation order is moot.** Nothing in F5 reads the surfaces. In any case, every one of the 24 surfaces
of the Golem, C2 and Gladius has at most one non-zero angle: (0, 0, 0) for both fuselages' horizontal planes, the wings
and the horizontal tail; (0, 90, 0) for the vertical fuselage and tails; (90, 0, 0) for `drag`. A later model that uses
them declares the order then.

### 5.2 Flight schema 2 (kind 3): every flight-model field (owner decision)

*Owner, 2026-12-01 (§10):* the reference model stays faithful to the client's data, and every field the client's
flight model reads from the ship records goes into the format now, grandfathered. So flight schema 2, a new
`(kind, schema)` pair in F2's format, carries **all of them**, not only the aerodynamics. Fields the reference model
does not use yet are still extracted and validated, so a later model needs no format change. They are listed below as
**carried, unused**.

**Where the fields are.** The client's flight controller reads its ship data from three records, whose layouts it
declares field by field. The extraction follows those layouts, cited by structure:

| Record and structure | Layout in the client |
|---|---|
| The flight controller's `IFCSParams` (top level, `accelerationData`, `damageHandling`, `noFuelParams`, `fuelUsageParams`, `partDamageParams`, `turbulenceParams`, `ifcsCoreParams`, `formationModeParams`) | `StarCitizen.exe 4.10.201.48085 sub_1447ff5c0` |
| `aerodynamicsParams` | `sub_1447fc6a0`; evaluated by `sub_1447ebed0` |
| `aeroSurfaces[]` | `sub_1447fc2b0` |
| `authoredMotionLimits`, `jerkProfile`, `commandControlParams`, `thrusterEfficiencyParams`, `ifcsCoreParams` members | `sub_1447f8030` |
| `afterburner`, `afterburnerNew` (with their capacitor fields) | `sub_1447fcd20` |
| `positiveLinearScale` / `negativeLinearScale` / `…AngularScale` | `sub_1447fe990` |
| `speedProfile` (limiters, time to full speed, rotation modifiers, proximity assist) | `sub_144800730` |
| Each fitted thruster's `SCItemThrusterParams` | `sub_1447fd840` |
| The hull's root part mass (vehicle XML) | F2 §2, unchanged |

**What schema 2 carries, by group.** Every field below is a record field with its path. For each group, the table
says what the reference model uses; everything else is carried, unused.

| Group | Fields | Used by the reference model |
|---|---|---|
| Speeds and modes | `scmSpeed`, `boostSpeedForward`, `boostSpeedBackward`, `maxSpeed`, `scmMaxDragMultiplier`, `maxSpeedPrecisionModeFullProximityAssist`, `maxSpeedPrecisionModeZeroProximityAssist`, `precisionMinDistance`, `precisionMaxDistance`, `precisionLandingMultiplier`, `precisionAccelCurve` | the four speeds (F4) |
| Angular limits | `maxAngularVelocity`, `speedProfile.angularVelocity`, `authoredMotionLimits.rotationMaxAcceleration`, `commandControlParams.maxAngularVelocityGoal`, `angularTrimLimits`, `angularTrimLimitsTransitionBuffer`, `gLimiterCurvePower` | `maxAngularVelocity`, `rotationMaxAcceleration` (F4) |
| Linear limits and shaping | `authoredMotionLimits.linearMaxAcceleration`, `linearLimiterType`, `pitchYawLimiterType`, `linearAccelDecay`, `angularAccelDecay`, the four top-level scales, `accelerationData` (limiters, scales, the two thrust power-assignment curves), `jerkProfile` (decays, jerk times) | `linearMaxAcceleration` (F4) |
| Speed profile | `speedProfile`: velocity limiters, `positive`/`negativeLinearTimeToFullSpeed`, the four rotation modifiers (enabled, mapping curve, smoothing), `proximityAssist` (its numeric fields and curves) | — |
| Afterburner | `afterburner` and `afterburnerNew`: every multiplier, ramp up, ramp down and pre-delay times, the ramp mapping curve, the capacitor (`capacitorMax`, regen rate and delay, idle, linear and angular costs, threshold ratio, angular capacitor scaling and its curve), and the three capacitor assignment curves (§ below) | `afterburner`'s multipliers (F4) |
| Aerodynamics | every `aerodynamicsParams` field: §5.3's coefficients and curves; `angularThrustModifier`, `linearThrustModifier`, `stabilityTorqueDerivative`, `dampingTorqueDerivative`, `maxControlTorqueCoefficient`, `torqueCoefficient`, `maxInducedRollCoefficient`, `yawInducedRollCoefficient`, `controlSurfaceMinLinSpeed`, `thrusterControlSurfaceMixRatioLerpTime`, `stallSpeedModifier`, and its `turbulence` block; plus `liftMultiplier`, `dragMultiplier`, and the eight `aeroSurfaces` with every field (`flatPlateSurface`, `flatPlateMultiplier`, `minLift`, `liftLevelFlight`, `negativeAoAMultiplier`, `torqueMultiplier`, …) | §5.3's fields |
| Thruster efficiency, fuel, no fuel | `thrusterEfficiencyParams`, `legacyThrusterEfficiencyParams` (atmospheric efficiency curve, maximum), `fuelUsageParams` (atmospheric modifier curve and multiplier, costs per 10 kN and idle, no-fuel threshold), `noFuelParams`, `noFuelParamsLegacy` | — |
| Damage and imbalance | `damageHandling` thrust thresholds, `partDamageParams` (lift and drag decrease, influence curves, roll and yaw torque), `torqueImbalanceMultiplier`, `torqueDistanceThreshold`, `thrusterTypesForAngularControl` | — |
| Core and turbulence | `ifcsCoreParams` (boot wait, spool up, stun threshold), `turbulenceParams` (cloud and wind mappings, amplitudes, ground turbulence and its noise) | — |
| Formation | `formationModeParams` hand-over times | — |
| Thrusters (per fitted port) | F2's fields, plus `minHealthThrustMultiplier`, `thrusterStrengthSmoothing`, `onlyActiveInVTOL`, `fuelBurnRatePer10KNewton` (and its resource-unit form), `noFuelThresholdRatio`, `shipIntegrityLossModifierCurve`, and the gimbal (`isFlex`; per axis the angle range, speed and acceleration) | F2's capacity, type and flags (F4) |

**Not carried** (presentation, interface text, or another system's data), each listed so it is a decision, not an
omission:
- `hudMessages`, `thrusterImbalanceMessage`, `formationModeParams.formationHudMessages`, `proximityAssistActiveMessage`
  (localisation keys);
- `aerodynamicFXParams` and `surfaceAnimations` (effects and animation variable names), the thrusters'
  `thrusterAnimDriver`, `nozzleAnimation` and gimbal joint and animation names (presentation);
- the thrusters' backwash fields and `signatureEmitterParams` (ground effects and signatures, not the ship's motion);
- `intoxicationModifierRef` (the pilot's state, not the ship's);
- `modifiers` and `modifiersLegacy`: zero references on all three ships. A nonzero one is an extraction error, until its
  record is understood.

**Encoding** (F2's rules, extended):
- coefficients, multipliers, ratios and scales in ppm; speeds in mm/s; angular rates in µdeg/s; accelerations in
  mm/s² and µdeg/s²; times in µs; distances in mm; forces in mN; all rounded half away from the record's `f32` widened
  to `f64`; vectors in the pack frame, angular triples mapped as F2 §3 maps them;
- curves as `(x, y)` ppm pairs in record order (an empty curve is allowed and kept empty);
- enumerations (`linearLimiterType`, `angularAccelerationLimiter`, `thrusterType`, …) as their record value's code from
  a closed table keyed by the enumeration's values in the record schema; an unknown value is an extraction error;
- booleans as `u8` (0 or 1);
- a reference to another record is never carried as a bare GUID. The three capacitor assignment references
  (`CapacitorAssignmentInputOutputDef` records) are carried as the referenced record's curve, with its GUID kept for
  audit;
- each field keeps its record path, and nothing is defaulted: a missing field is an error naming the ship and the
  path.

**Validation** (at decode, in `uc-pack`, for every carried field, used or not): finite values; the unit ranges of the
encoding (every value fits its integer, and times, rates, capacities and multipliers are non-negative); curves at most
63 points; enumeration codes known; the three ships' records reproduced by the archive test. The evaluation-level
admission of a curve (§5.3: triples, increasing knots, monotone segments) applies to the curves a model evaluates.
A later model that evaluates more curves adds their admission, without a format change.

**Who changes what:** the writer (`scviewer-core/src/flight_data.rs`) and `uc-pack/src/flight.rs` gain the schema.
Prep re-writes the three ships' packs, the prepared records and their digests.

**Requirements:** the reference model (and the substitute) require `(flight, 2)` instead of `(flight, 1)`. A schema-1
pack is refused before play. The reference model's tag becomes `REF` version 2, so its checkpoints and rules identity
change.

**Tests:** the archive test reproduces every carried field of the three ships against their records, and lists the
not-carried fields it skipped. The cross-target decode re-encodes to equal section digests (F2 §2's exit, extended).
Refusals: a missing field, an unknown enumeration value, a nonzero `modifiers` reference, a curve of 64 points, a
non-finite value.

**The Golem's aerodynamic values** (`EntityClassDefinition.Controller_Flight_DRAK_Golem`), for orientation:

| Field | Value |
|---|---|
| Base lift / drag | 8 / 1.2 |
| Max pitch lift / max yaw lift | 500 / 18 |
| Max pitch drag / max yaw drag | 230 / 180 |
| `liftInducedDragReductionFactor` | 35 |
| `landingGearDragCoefficient` | 300 |
| `liftMultiplier` / `dragMultiplier` | 7 / 5 |
| `stallSpeedModifier` | 1 |

### 5.3 The law (Sourced, with declared parts)

**The client** (`StarCitizen.exe 4.10.201.48085 sub_1447ebed0`; its parameter layout `sub_1447fc6a0`; the dynamic
pressure `sub_1447e7630`; the airflow frame `sub_1447b2cf0`). In the ship's local frame, written in pack axes: `x`
forward, `y` right, `z` up. The client's local frame is Cry's, with forward +Y. The law reads velocity components by
role (forward, right, up), so `K`'s swap of forward and right changes nothing.
- **Airflow.** `u` is the air-relative velocity in the ship's frame: its velocity minus the sample's wind, both in its
  parent frame (§4.4), rotated into the body frame (row 6). `q = ½ ρ |u|²`.
- **Angles.** `α = −atan2(u_z, u_x)` and `β = −atan2(u_y, u_x)`, in radians. Their normalised forms are
  `α̂ = clamp(α ÷ (π/2), −1, 1)` and `β̂ = clamp(β ÷ (π/2), −1, 1)`. The cosines take the radians; the curves take the
  normalised values.
- **Lift coefficient:**

  ```
  C_L = cos α · cos β · baseLift  +  sign(α̂) · P(|α̂|) · maxPitchLift  +  Y(|β̂|) · maxYawLift
  ```

  `P` is `pitchLiftCoefficient` for `α̂ ≥ 0` and `invertedPitchLiftCoefficient` otherwise. `Y` is
  `yawLiftCoefficient`.
- **Lift:** `L = C_L · q · liftMultiplier`, a force along a constant local axis.
- **Drag:**

  ```
  D = [ baseDrag · q  +  L² ÷ max(ε, liftInducedDragReductionFactor² · q)
        +  P_d(|α̂|) · maxPitchDrag · q  +  Y_d(|β̂|) · maxYawDrag · q  +  gear ] · dragMultiplier
  ```

  It acts opposite `u`. `P_d` and `Y_d` are `pitchDragCoefficient` and `yawDragCoefficient`. `gear` is
  `landingGearDragCoefficient · q` when the gear is deployed, half that while it moves.
- **No reference area:** the coefficients already include it.
- **Acceleration:** force ÷ mass. The client's lift and drag here are forces with no torque.

**Parts F5 declares** (each a register row):
1. **The lift axis** is local +Z (pack +Z), which the client's constant axis most likely is.
2. **The curve evaluator.** The client's `BezierCurve` evaluator was not traced. The data shows each curve as triples
   `(in-handle, knot, out-handle)`: 15, 15, 9, 6 and 6 points on the Golem's five curves. F5 evaluates it as
   follows, on curves admitted by the contract below:
   - at `x` at or below the first knot's x, the first knot's y; at or above the last knot's x, the last knot's y;
   - otherwise, in the first segment whose knots bracket `x`, the cubic Bézier `(knot_k, out_k, in_{k+1},
     knot_{k+1})`. Its parameter is found by 52 bisection steps on its x component, keeping the half where
     `x(s) < x` changes. Then the y at that parameter.

   Any such evaluator passes through the knots. So every case evaluated at a knot (the free fall below) does not depend
   on this choice. `useLUT` (false on all five) is recorded.

   **Curve admission** (review r1, finding 7), in exact integers on the ppm points, at `Content::new`. A curve
   failing any rule refuses the content, so the evaluator never meets an undefined case at run time:
   - **non-empty:** at least one triple, and a point count that is a multiple of 3, at most 63 points (21 knots);
     a single triple is a constant curve (its knot's y);
   - **domain:** every point's x within `[−2 × 10⁶, 2 × 10⁶]` ppm and every y within `[−10⁷, 10⁷]` ppm;
   - **knots strictly increasing in x;**
   - **every segment monotone in x.** With `a = x(out_k) − x(knot_k)`, `b = x(in_{k+1}) − x(out_k)` and
     `c = x(knot_{k+1}) − x(in_{k+1})`, the derivative of `x(s)` is `3(a(1 − s)² + 2b s(1 − s) + c s²)`. That is
     non-negative on [0, 1] exactly when `a ≥ 0`, `c ≥ 0`, and `b ≥ 0` or `b² ≤ a c` (`i128`). With strictly
     increasing knots, `x(s)` is then strictly increasing, the parameter for each `x` is unique, and bisection finds
     it. The Golem's five curves pass. Two of its segments rely on the `b² ≤ a c` case: `invertedPitchLift`'s first
     and `yawLift`'s first, whose handles cross. The archive test checks the C2's and the Gladius's. A route ship whose
     curves fail is refused at prep, and this brief is revisited.

   **Coefficient admission:** every coefficient and multiplier (base, max, `liftMultiplier`, `dragMultiplier`,
   `landingGearDragCoefficient`) in `[0, 10¹⁰]` ppm (0 to 10,000); `liftInducedDragReductionFactor` in
   `[1, 10¹⁰]` ppm (a zero factor is refused). The Golem's largest is 500.
3. **The induced-drag guard.** `L² ÷ (k² q)` with `L = C_L · q · liftMultiplier` is computed as
   `(C_L · liftMultiplier)² · q ÷ k²`. It equals the client's term wherever its guard `ε` is inactive, it is exactly 0
   at zero airspeed, and it needs no value for `ε`.
4. **The gear** is retracted: F5 has no gear state, so `gear` = 0. F7 may add gear state, and with it this term.
5. **The mass** is the root part mass F2 carries (provisional in F2 §3). The client divides by the ship's physics mass.
6. **Carried, unused.** `stallSpeedModifier` and every field §5.2 lists as unused are carried and validated, and not
   read by this law. Trigger: a ship whose unused fields would change the client's motion (for `stallSpeedModifier`, a
   value other than 1; the three route ships hold 1). Consequence: that behaviour (stall onset, jerk shaping, the
   capacitor, proximity assist, damage, fuel) is missing from the reference model, and a later model can add it
   without a format change.
7. **Drag is never negative.** A drag curve may evaluate slightly below zero between knots (the Golem's
   `pitchDragCoefficient` passes from 0.003 to 0 to 1), so the drag bracket is clamped at 0 before
   `dragMultiplier`. Drag therefore never pushes along the airflow.

**Finite intermediates.** Under the admission bounds, the density bound (§4.2) and the 2²⁴ mm/s cap: `q` is at most
5 × 10¹³ Pa; `|C_L|` at most 2.1 × 10⁵; lift at most about 10²³ N; and induced drag at most about 10⁴⁴ N (with the
factor at its 10⁻⁶ minimum). The mass is at least 1 g. Every `f64` value stays below 10⁶⁰, far from overflow. At zero
airspeed the aero term is zero without evaluating `û` or the angles (no 0 ÷ 0). A purely vertical or purely lateral
airflow reaches `atan2(±0, 0)`, which `libm` defines (±0, or ±π for a negative zero x; `β = 0` in the free-fall
example). So no intermediate is infinite or NaN, and the result saturates at ±2⁴⁰ µm/s² (row F5-8).

**An example the tests use: the Golem falling level.**
- `u = (0, 0, −v)`, so `α = π/2` and `α̂ = 1`, and `β = 0`.
- **Lift is zero:** `cos α` vanishes; `P(1)` is the knot (1, 0); `Y(0)` is the knot (0, 0).
- **Drag** is `(1.2 + P_d(1) · 230) · q · 5 = 1,156 q`: `P_d(1)` is the knot (1, 1), and `Y_d(0)` the knot (0, 0).
- **Terminal speed** is `v_t = √(2 m g ÷ (1,156 ρ))`. With the root mass of 69,217 kg it is about 34.6 m/s at the
  datum, and 36.6 m/s at 1 km.

Every curve value here is a knot, so the declared evaluator does not enter.

### 5.4 In the reference model's step

The aerodynamic acceleration `a_b` (body frame, µm/s²) is a disturbance the envelope controller compensates within its
box, as it compensates gravity. F4's seam and integrator are unchanged.
- **The control law:** `dv = clamp(e − g_b − a_b, −a⁻, +a⁺) + a_b`. The integrator adds `R dv` (row 7) and `g`.
- **The hold:** every `|e_i| ≤ 1`, and the extended exact test: `n = −Mᵀg − a_b · (q·q)` lies in
  `[−a⁻ · q·q, +a⁺ · q·q]` per axis, in `i128`. Every term stays below 2¹⁰⁵. A ship cruising in air at its target, with
  thrust to spare, therefore holds exactly, as in vacuum.
- **Zero in vacuum:** with `density = 0`, `a_b` is exactly zero. Every vacuum test of F4 (R1–R7, creep, contact, the
  corpus) is unchanged.
- **Linear only:** the client's lift and drag are forces without torque. The envelope controller has no inertia (F0
  decision 3), so angular control stays the records' rate envelope.
- **Drag never reverses the airflow** (Declared): per tick, the drag term's change of velocity along `u` is clamped to
  at most `|u|`, so explicit integration cannot overshoot. Lift is not clamped.
- **Input and output bounds:**
  - the airspeed input is `u` (velocity minus wind, §4.4) rounded half away to mm/s (row F5-7), capped at 2²⁴ mm/s
    (16.8 km/s) by F4's never-overshooting cap; above the cap, the force is that of the cap;
  - each output component is rounded half away to µm/s² and saturated at ±2⁴⁰ (row F5-8).
- **Actuation:** the applied fraction includes the aero compensation.
- **Capabilities** are unchanged: at zero airspeed there is no aero force, so `hover` remains the gravity test, and
  `min_flying_speed` stays zero.

**Evaluation** (`f64` under §6's contract). Once per asset, the coefficients and curve points from their ppm integers.
Per tick in atmosphere, in this order:
1. `u` (m/s), `ρ` (kg/m³) and `q` from the integers;
2. `α`, `β` by `libm::atan2`, then `α̂`, `β̂`;
3. the five curve values (row F5-11);
4. `C_L`, `L` and `D` as written above;
5. the drag clamp;
6. the acceleration `(L ẑ − D û) ÷ m`;
7. one rounding per component.

### 5.5 The substitute model

It reads the same sample: gravity as today, and density through a trivial linear damping, its own declared rule
(`dv −= density × u ÷ 2³⁰`, truncated). So a test proves that the atmosphere crosses the seam to a second model. It keeps
no aerodynamics of its own, and requires `(flight, 2)` like the reference model.

## 6. Determinism

Everything that enters state is an exact integer, or F4's quantised arithmetic, or one of the `f64` paths below. Each
`f64` result is quantised to an integer before it enters state.

**Integer throughout:** the gravity law and sources (§3), the spin phase (§2.1), crossings (§2.5), containment, the hold
test, the controller and the integrator.

**`f64` with `libm`, for the transcendental functions:** `exp`, `ln` (density), `atan2`, `cos` (aero), `sin`, `cos`
(spin).

**Why `libm` rather than integer approximations.** It is the contract F4's orientation and contact paths and F3's
terrain sampler already use, and the determinism script already checks it. An integer approximation of `exp` or `atan2`
would need its own error proof and would follow the client's laws less closely, without making the result more
deterministic.

**Why these paths give the same bits on Windows and Linux:**
- Their inputs are integers converted exactly (all below 2⁵³; `n(t)` and `D` are rounded once by IEEE round-to-nearest),
  or raw `F32` bits widened exactly.
- The operation order is fixed and written (§2.1, §4.2, §5.4).
- `+ − × ÷ √` are correctly rounded IEEE-754 binary64 on both x86-64 targets (SSE2, no x87).
- `libm` is pure Rust, compiled from the same source for both.
- The canonical build forbids FMA contraction, `mul_add` and CPU flags (`docs/04-persistent-universe.md` §3).
- Each result is rounded once into its integer unit.

| Path | When | Quantised to |
|---|---|---|
| Spin quaternion | once per spinning body per tick | F4's canonical quaternion (row 8) |
| `H = top ÷ ln(p₀ ÷ 10⁻⁴)` | once per body at admission | used only inside the density path |
| Density | per sample in atmosphere | mg/m³ (F5-10) |
| Aero coefficients and curves | per tick in atmosphere | µm/s² per component (F5-8) |

**Witnesses** (`scripts/check_determinism.ps1`, both targets, a `uc-conformance` line each):
- spin quaternions at ticks 0, 1, a quarter, half and three quarters of a revolution, `P_ticks − 1`, `P_ticks` and 2⁴⁰;
- gravity vectors at the centre, on each axis, at `r₁` and one µm either side, at `R_out` and one µm either side, and at
  Lorville's pivot;
- density at the datum, at 1 km, 10 km, the top and one µm either side of it;
- aero accelerations at 13 airflow directions (each axis both ways, the diagonals, a near-zero speed and the cap), and
  each curve at its knots, its ends and between;
- the crossing corpus;
- a free fall's final state hash.

## 7. Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound / overflow |
|---|---|---|---|---|
| F5-1 | s-units → µm for the gravity law and the altitude (`÷ 3,600`) | stage 2, in a body frame | half away | inside a grid of ≤ 2⁴⁸ µm: below 2⁴⁹ |
| F5-2 | `r̂ = ⌊√(Σ pᵢ²)⌋` | stage 2 | floor (`u128::isqrt`) | `Σ pᵢ² < 2¹⁰⁰` |
| F5-3 | the gravity magnitude, then each component `g · pᵢ ÷ r̂` | stage 2 | half away | below 2¹²⁶ |
| F5-4 | a gravity vector rotated down a link (`rotate_t`) | stage 2, per link | half away (F4 row 6) | `|g| ≤ 2³¹` |
| F5-5 | a body's Ω in w-units | once per body | half away | `|Ω| ≤ 2⁴⁰` |
| F5-6 | the spin quaternion | once per body per tick | F4 row 8 | unit scale |
| F5-7 | airspeed → mm/s, then the 2²⁴ mm/s cap | stage 3, in atmosphere | half away; the cap truncates (F4 row 4) | |
| F5-8 | aerodynamic acceleration → µm/s², after the non-reversal clamp | stage 3, in atmosphere | half away | ≤ 2⁴⁰ per component |
| F5-9 | flight schema 2 coefficients and curve points → ppm | at prep | half away (F2's rule) | |
| F5-10 | density → mg/m³ | stage 2 | half away, once | ≥ 0, ≤ 2⁴⁰ |
| F5-11 | curve evaluation (52 bisection steps) | stage 3 | none of its own; `f64` inside F5-8 | admitted curves only (§5.3) |
| F5-12 | the air's velocity carried down from the body frame (§4.4) | stage 2, per ship link | F4 row 9 | F4's link bounds; refused carry → vacuum |

## 8. Tests and exit checks

### PR 1

- **The pad returns** (F0 acceptance).
  - Lorville's XL top pad, carried through hangar → city → Hurston → star, is bit-identical in s-units and orientation
    at tick 0 and at tick 535,680.
  - At a quarter revolution the pad is turned by −90° about pack +Z, within F3 §6's chain bound.
  - `q(t + 535,680) = q(t)` exactly at random ticks; for a synthetic 19,836,001 ms period, after 59,508,003 ticks.
- **A body-fixed entity stays fixed.** A Golem holding in the Lorville hangar frame (grid gravity), and a body entity at
  rest in Hurston's frame, for 36,000 ticks: the frame-local pose is bit-identical and the velocity exactly zero. Their
  star-frame position, derived through the chain at each tick, follows the rotation within the bound.
- **Hover within the lattice.**
  - The Golem, C2 and Gladius at identity orientation above Lorville (body source) and in both hangars (grid source)
    hold every tick for 36,000 ticks, with zero velocity and the applied +Z fraction equal to `g_b ÷ a⁺_z`, truncated.
  - At the quantum arrival radius (1.802 m/s²) they hold in any of the 24 axis-aligned orientations.
  - Edges: a synthetic +Z limit equal to `|g_b|` holds; one µm/s² less descends by exactly one v-unit per tick, the
    exact `g − a⁺`.
- **The client's law.** The magnitude at `r₁` and one µm either side, at `R_out` and one µm either side, at the arrival
  radius and at Lorville's pivot, against an independent exact oracle (rational arithmetic), within F5-1 to F5-3.
  Also:
  - continuity at `r₁`;
  - `r₀ ≥ R_out` gives a constant law to `R_out`;
  - the vector is radial and exact on the axes, and zero at the centre;
  - a positive `fGravity` points outward.
- **Grid rule (§3.1).** F3's cases, with row 5 now continuing to the parent:
  - a zero, non-inheriting grid takes its parent's gravity;
  - a nonzero, inheriting grid takes its parent's;
  - a nonzero, non-inheriting one overrides it;
  - the hangar's −9.81 Z rotated into a rotated, translated ship frame equals an independent computation with the
    quantised matrices;
  - a passenger's sample is the same whichever entity id steps first (the snapshot);
  - `OutOfRange` gives the vacuum;
  - admission refuses `R_out` beyond the body grid.
- **Spin.**
  - The reflection identity of §2.2 on random axes and angles; the client's Cry quaternion maps to `spin(+Z, −θ)`.
  - A body frame with a non-identity `q_epoch` (a rotated synthetic body) turns about its own +Z: its `+Z` column is
    fixed at every tick, and the pad test above passes for it too.
  - A body whose `spin_axis` is not +Z is refused; a body whose stored phase is 1 µdeg (`Degrees`) is refused, and
    one with `DeclaredConstant` 0 is admitted.
- **Which tick** (§2.4; review r1, finding 1).
  - A fresh session's first tick reads `q(0)` at stages 1–5 and publishes `q(1)`.
  - For a crossing committed at tick `k`: the published body-frame pose composed with the published `q(k)` equals the
    star-frame pose the integrator reached, within the link bound. The same holds at ticks `k − 1` and `k + 1`.
  - A command reframe into the body frame at tick `k` uses `q(k − 1)`.
  - A checkpoint at ticks `k − 1`, `k` and `k + 1` around a crossing, restored and stepped, gives publications and
    state hashes identical to the uninterrupted run.
- **Link bound** (§2.4; review r1, finding 3).
  - Every link F4 admitted is admitted (F4's tests unchanged); so is a body link at 2,000 km.
  - At the boundary: `max |Ωᵢ| · max |dᵢ|` exactly 2⁹² admitted and 2⁹² + 1 refused, with the largest operands
    (`|Ωᵢ|` = 2⁴⁰ against `|dᵢ|` = 2⁵², and `|Ωᵢ|` = 1 against `|dᵢ|` = 2⁸⁶ − 1); `Ω = 0` with `d` at the admitted
    maximum; both targets.
  - A body-link round trip's velocity error is within the stated bound.
- **Combined boundary bound** (§2.4; review r1, finding 5). A synthetic body with `max |Ωᵢ| · D_b` exactly 2⁹² is
  admitted, and its exit at `D_b` commits; one more w-unit of rate is refused. An entity restored beyond `D_b` stays in
  the body frame with its parent's gravity source and retries each tick (the defined outcome). Overlapping sibling exit
  bands are refused.
- **The air in carriers** (§4.4; review r1, finding 2).
  - A Golem at rest in the frame of a C2 flying at 100 m/s through Hurston's air: its wind is the C2's velocity
    negated, rotated into the C2 frame.
  - A rotating carrier (yawing at 10 °/s) with the Golem 20 m off its axis: the wind includes the `Ω × r` term.
  - Swapped entity ids give the same sample (the snapshot).
  - The same motion expressed on either side of a frame change (the Golem in the C2 frame, then reframed to the body
    frame with the same world motion) gives the same air-relative velocity within the carry bound.
  - In the city and hangar frames the wind is exactly zero; a carry refused by the link bound gives the vacuum.
- **Crossings** (F0 acceptance: "each frame crossing committed once").
  - **Model-independent** (scripted motion, a body entity): radial in through the sphere, a dwell in the 1 m band,
    out; a tangential pass along the boundary; an oscillation of ±0.5 m about `r`. Each crossing increments the
    membership epoch exactly once, the entity is never reframed twice in a row, and the corpus records the count.
  - **Flight-dependent** (the Golem, reference model): from the 1,050 km arrival radius out to 2,100 km and back. One
    exit and one entry, with the velocity across each within the bound.
  - **End-state membership** (review r1, finding 4):
    - an outside-to-outside chord through the sphere within one tick commits nothing, and the corpus records zero
      crossings;
    - a high-speed entry (from 3,000 km out to inside in one tick) and exit (from inside to 3,000 km) commit one
      crossing each, on that tick;
    - a tangent path ending exactly on the sphere enters (closed containment); one ending one s-unit outside does not;
    - a two-level case (a synthetic moon's grid inside a planet's) enters both in one tick, as two crossings, outermost
      first, and exits both in one tick, innermost first.
  - A reframe that would leave the range is not committed. Checkpoint and replay in the band, across each crossing and
    across the chord tick; swapped ids give the same result.
- **World schema 2.** `uc-pack` round trip and refusals (each new model with two raw values, a wrong model, an `si` out
  of range). The archive test reproduces Hurston's three new fields and the Sourced notes. The parser fixtures pass
  on both targets, and schema 1 still decodes.
- **Admission.** A spinning grid above 2⁴⁸ µm, overlapping sibling body grids and an out-of-range period are each
  refused at session creation.
- **Publication.** `UcFrame.orientation` of Hurston at two ticks differs as `q(t)`; a body without spin publishes its
  static words; `UC_CAP_ENVIRONMENT` is set. The game builds, and its corpus run equals `uc-bot`.
- **Seam.** The hover and crossing cases run with the substitute model.
- **Corpus.**
  - New flight-dependent cases per model: `hover-body`, `hover-grid`, `body-spin` and `grid-crossing`.
  - The model-independent `crossing`, on a synthetic world fixture (a body with a grid, a city, a hangar) committed in
    `uc-pack`'s fixtures.
  - `scripts/check_determinism.ps1` equal on both targets.
- **Regression.** F4's data-match rows (R1–R7, synthetic in CI and real at prep), creep and contact pass unchanged:
  their environments are zero.
- **Cost.** µs per entity-tick with 1,000 ships in Hurston's frame, with gravity, on Windows and Arch, against §2.4's
  3 µs at p99, beside F4's figure.

### PR 2

- **Density.** The values at the datum, Lorville, 10 km and the top against an independent oracle. At `h = 0` the
  result is exactly `ρ₀` rounded. At the top it is the 10⁻⁴ atm density; one µm above, 0 with `in_atmosphere` false.
  Below the datum it is clamped to the datum. §4.2's admission tests, and §4.3's override-path tests for `t`.
- **Free fall** (F0 acceptance). A ship with the Golem's flight schema 2 records and zero thrust (a synthetic flight
  section, so the controller can apply nothing) starts level, at rest, 1 km above Hurston's datum, and falls to the
  datum.
  - **The oracle:** the laws of §3.2, §4.2 and §5.3 integrated tick by tick in the integrator's order, in exact
    rational arithmetic where they allow and in 256-bit floating point for `exp`, with no lattice.
  - **The budget,** predicted before the run: rows F5-1 to F5-10 per tick, and F4's rows 6–7.
  - **Acceptance:** the velocity at every tick is within the budget of the oracle. The final speed and the time to the
    datum are reported beside the continuous law's closed form (reported, not gating).
- **Terminal speed** (F0 acceptance). The same ship, started at `v_t(h)` at a fixed altitude (34.6 m/s at the datum by
  §5.3's example), changes velocity in one tick by no more than the rounding budget. A long fall through a synthetic
  constant-density atmosphere converges to `v_t` within the budget and stays there for 600 ticks.
- **Drag and lift cases,** against an independent oracle of §5.3:
  - level forward flight at 100 m/s; a 10° pitch up and down (the inverted curve); 10° sideslip either way; backward
    flight (both angles clamped);
  - each curve between knots, at its ends and beyond them;
  - zero density gives exactly zero, and so does zero airspeed;
  - the 2²⁴ mm/s cap; the non-reversal clamp on a light synthetic ship;
  - near-zero dynamic pressure (1 mm/s at the top's density) gives a finite force that rounds to zero;
  - the admitted extremes (every coefficient 10⁴, curves at ±10, density at its bound, the airspeed cap) stay finite
    and saturate at ±2⁴⁰ µm/s²; a drag curve dipping below zero gives zero drag, not thrust.
- **Curve and coefficient admission** (§5.3; review r1, finding 7). Each refused at `Content::new` with the ship's
  name and the curve's path: no points; 7 points; 66 points; a knot repeated in x; knots reversed; a segment with
  `b² = a c + 1` (and `b² = a c` admitted); `a = −1`; an x or y one ppm out of its domain; a coefficient one ppm above
  10¹⁰; a zero `liftInducedDragReductionFactor`. A single-triple curve evaluates as a constant. Bisection on a
  segment with crossed handles (the Golem's `yawLift`) matches an exact rational oracle within 2⁻⁵⁰ in `s`.
- **The hold in air.** The Golem at its SCM target in level flight through Hurston's air holds exactly for 600 ticks,
  with the applied fractions equal to the aero compensation. With drag above its thrust, it slows by exactly the
  excess.
- **Flight schema 2.** `uc-pack` round trip and refusals; the archive test against the three controllers' records,
  field by field; equal section digests on both targets; a schema-1 pack refused under the new ruleset; F4's data
  match re-run on the new packs.
- **Seam** (F0's exit for F5): the free fall, the hover and the substitute's damping through the same consumers,
  replayed equally on both targets and surviving restore at every boundary.
- **Corpus.** `free-fall`, `terminal` and `aero-cruise` per model, equal on both targets.
- **Cost** with aerodynamics, as in PR 1.

## 9. Register rows (`docs/04-persistent-universe.md` §4)

Sourced rows cite the client; declared rows say when the choice matters (its trigger) and what follows (its
consequence). §12 lists the declared ones again, as the review inventory.

| Row | Value | Provenance |
|---|---|---|
| Body spin | `q(t) = q_epoch ⊗ spin(+Z, −θ(t))`, `θ = 2π (1,000 t mod 60P) ÷ 60P`; one turn per `fRotationSpeed` real hours; a function of content and tick (no state) | **Sourced**: law, axis and sense `StarCitizen.exe 4.10.201.48085 sub_14270b070`, rate `class_1483bd990__vf252`; `−θ` in the pack basis by the reflection |
| Spin tick | the state published as tick `k` uses `q(k)`; tick `k`'s stages 1–5 read `q(k − 1)`, stage 6 `q(k)` | **Declared**, from the host's convention (`host.rs:285-341`) |
| Spin epoch | phase 0 at tick 0; a nonzero stored phase refused | **Declared** (the client keeps no phase) |
| Spin axis | the body frame's local +Z; `planetAxis` must agree | **Sourced** (`sub_14270b070`); the agreement check declared |
| Carried in body frames | no centrifugal or Coriolis terms inside a body frame | **Declared** |
| Rotating-link bound | `‖Ω‖ ≤ 2⁴⁰` and `max |Ωᵢ| · max |dᵢ| ≤ 2⁹²` (replaces F4's `‖d‖ ≤ 2⁵²`), one exact `u128` product | **Declared** (re-registered from WP-F4) |
| Body admission | spinning grid ≤ 2⁴⁸ µm; `max |Ωᵢ| · D_b ≤ 2⁹²`; sibling body grids disjoint by `2h`; `|g₀| ≤ 2³⁰` µm/s²; checked `R + decay`, `R + height`; `R_out ≤ 2⁴⁸` µm and within the body grid; atmosphere height > 0 | **Declared** |
| Grid crossings | stage 6, by end position; entry inside the closed sphere, exit beyond `r + 1 m`; repeated to a fixed point (exits, then entries); bodies only | **Declared** |
| Gravity: grid rule | a grid's own nonzero, non-inheriting gravity overrides; otherwise the parent's, rotated in; never added | **Sourced** (`class_148c51ff8__vf121`, `class_148c4d120__vf3`); amends WP-F3 §5.3 rows 4–5 |
| Gravity: the body grid's rows | the body law inside the grid within `R_out`; beyond it, the parent's; zero past the root | **Declared** |
| Body gravity law | full `fGravity` to `r₁ = min(R + decay altitude, R + 1,000 AtmoHeight)`, then `((R_out − r) ÷ (R_out − r₁))²` to zero at `R_out`; falloff on | **Sourced**: `sub_142713e00`, `sub_14667f2f0`, `sub_14665de20`, `class_148c4ab80__vf5`; falloff default `sub_1426ec3f0` |
| Body gravity: the near-centre test | omitted | **Declared** (separate row; see §12) |
| Body gravity and decay units | m/s² and m | **Sourced** (the law; previously declared, WP-F3) |
| Atmosphere membership | the nearest body ancestor's, through grids and interiors; no body ancestor is vacuum | **Declared** |
| Altitude | `max(0, |p − C| − R − offset)`, offset 0 | formula **Sourced** (`sub_142674580`); offset **Declared** 0 |
| Pressure profile | `p₀ · exp(−h ÷ H)`, `H = top ÷ ln(p₀ ÷ 10⁻⁴)`; admitted only with `t = 0` | terms **Sourced** (`sub_142674580`, `class_1483bd990__vf4_off72`, `class_1483bd990__vf254`); the incoming value `= p₀` and the `t = 0` restriction **Declared** |
| `PressureLinearFalloffInterpolation` | the pivot's override, else its class's (0.0 for Hurston) | value **Sourced** (DataCore); that the client reads this field **Declared** (inferred from its offset) |
| Atmosphere boundary and admission | `in_atmosphere` to `top`, vacuum above; airless when the pressure raw is 0; `Atmospheres` on `F32`, `10⁻⁴ < p₀ ≤ 1,000` atm, `1 ≤ T_base ≤ 10,000` K; density ≤ 3.53 × 10¹¹ mg/m³ | **Declared** |
| Pressure unit | atmospheres | **Sourced** (`sub_143e71390`; previously declared, WP-F3) |
| Density | `ρ = p · 101,325 ÷ (287.058 · T_base)`; composition and humidity unused | **Sourced** (`sub_143e71390`) |
| Speed of sound | `√(1.4 · 287.058 · T_base)` m/s; not used by F5 | **Sourced** (`sub_1447e7630`) |
| Client constants | 10⁻⁴ atm at the top; 101,325 Pa/atm; 287.058 J/(kg·K); γ 1.4 | client constants, cited (`sub_142674580`, `sub_143e71390`, `sub_1447e7630`) |
| Air velocity | at rest in the body frame (no wind map); carried down to the entity's parent frame from the stage-1 snapshot; no shielding by carriers | **Declared** |
| World schema 2 | `atmosphere_height` (km), `base_temperature` (K), `pressure_linear_falloff` (fraction, with its source) | **Sourced** fields (the last one's reading declared) |
| Aerodynamics law | `q`, `α`, `β`, `C_L`, lift, drag with induced, pitch and yaw terms, from `AerodynamicsParams` | **Sourced** (`sub_1447ebed0`, `sub_1447fc6a0`, `sub_1447e7630`, `sub_1447b2cf0`) |
| Aerodynamics: whole ship, not surfaces | the reference model reads the controller's law; F2's aero surfaces are carried and unused | **Sourced** law; the scope change amends WP-F0 and WP-F2 (§13) |
| Aero declared parts | lift along local +Z; the Bézier evaluator and curve admission; the induced-drag guard by cancellation; drag bracket ≥ 0; gear retracted; root mass; `stallSpeedModifier` unused; coefficient bounds | **Declared** (each in §12) |
| Aero structure | linear only, no torque; compensated in the thrust box; zero in vacuum; 2²⁴ mm/s input cap; drag never reverses the airflow | **Declared** (no torque agrees with the client's function) |
| Flight schema 2 | every flight-model field of the controller's `IFCSParams` and the fitted thrusters' `SCItemThrusterParams` (§5.2), presentation fields excluded by list; units per §5.2 | storage units (WP-F2's rules); layouts **Sourced** (`sub_1447ff5c0`, `sub_1447fc6a0`, `sub_1447fc2b0`, `sub_1447f8030`, `sub_1447fcd20`, `sub_1447fe990`, `sub_144800730`, `sub_1447fd840`); **owner decision** 2026-12-01 |
| Carried, unused | every §5.2 field the reference model does not read, extracted and validated | **owner decision** 2026-12-01 (grandfathered for a later model) |
| Determinism | `libm` `f64` for `exp`, `ln`, `atan2`, `sin`, `cos`, each quantised once | **Declared** (F4's contract) |
| Rounding | rows F5-1 to F5-12 | **Declared** |

## 10. Owner decisions and questions

**Owner decision, 2026-12-01: the flight model's data and direction** (recorded beside D21 in
`docs/04-persistent-universe.md` §8):
- **Taking in the ship fields is confirmed.** Whatever data the reference flight model needs goes into the format now,
  grandfathered: flight schema 2 carries every flight-model field the client's model reads from the ship records, not
  only the aerodynamics (§5.2). Fields the reference model does not use yet are extracted and validated all the same,
  and listed as carried, unused.
- **The reference model stays faithful to the client's data** for now.
- **Our own flight model is iterated independently,** once a harness exists that can be played for feel and evaluated
  for efficiency and options in NPC fights.
- **The intended direction is a more restrictive model:** less rotating on the spot, and no levitation without VTOL, to
  make air combat, ground delivery and air support more strategic.
- **The seam stays where it is,** so that the later model replaces the reference model without touching the rules.

This confirms and widens the coordinator's earlier delegate decision on flight schema 2, which covered the
aerodynamics only.

**Owner questions:** none open. The declared items in §12 are choices the data cannot make; none of them changes F6's
or F7's acceptance on the route.

## 11. Out of scope

- Our own atmospheric flight model, aerodynamic torque, VTOL capability and runways (D21, after Phase 1).
- The aero surfaces' use, and their rotation order (a later model's).
- The quantum leg, including whether gravity acts in transit, and its arrival frame (F6). F5's crossing rule is ready
  for an arrival inside the grid.
- Pad spawn, approach, touchdown and gear state (F7); gravity on walking bodies and the capsule motor (F8); shielding
  in carriers' holds (F7, F8).
- Presentation: the HUD's altitude and atmosphere readouts, Mach effects, and the other effects (F9).
- Pressurised rooms, weather, turbulence and wind maps.
- Terrain-relative altitude (the coarse map is F7's, for clearance).
- Events for frame crossings, and swept transit events (F6, F9, Phase 2).

## 12. What stays Declared

Each approximation, when it matters (trigger) and what follows (consequence). None is triggered by a route value
unless the row says so.

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Spin epoch: phase 0 at tick 0; nonzero phase refused | 2.2 | always (the phase is ours) | the body's phase differs from any live server's; content with a stored phase is refused |
| Spin tick convention | 2.4 | always | none beyond the host's own convention; restore needs no stored orientation |
| Carried in body frames | 2.3 | any flight in a body frame | no centrifugal (Hurston 0.495 m/s², 5 % of g at the surface) or Coriolis (0.28 m/s² at 200 m/s) acceleration |
| Max-norm link bound | 2.4 | a link with a large rate and offset | on diagonals it admits up to 3 × the Euclidean product 2⁹² (the cross product's arithmetic still fits); every link F4 admitted stays admitted |
| Body admission bounds, crossing margin 1 m | 2.4, 2.5 | a body beyond them | refused at session creation; an entity restored beyond `D_b` stays in the body frame |
| Crossings by end position | 2.5 | a chord through a grid within one tick | no crossing committed; no rules state differs |
| Body grid rows 1–2, zero past the root | 3.1 | a body whose parent frame has gravity | beyond `R_out`, the parent's gravity, not the planet's zero; on the route the parent has none |
| Near-centre test omitted | 3.2 | a point within about `√R_out` m of a body's centre (1,039 m for Hurston, 999 km under the terrain) | the client may differ there; nothing flies there |
| Atmosphere height 0 refused | 4.2 | a body with no atmosphere height | refused until a route needs one (the client's law would end its gravity at the surface) |
| Atmosphere membership through interiors; stations vacuum | 4.1 | an entity in a hangar or station | hangar under a body: that body's air; station interiors: vacuum for flight |
| Altitude offset 0 | 4.2 | a body whose client flag applies its ±12 km offset | its atmosphere would sit up to 12 km off; the field was not found in data |
| Incoming pressure `= p₀`; `t = 0` only | 4.2 | the incoming value is something else; a body with nonzero `t` | every density would scale by that value's ratio to `p₀`; a body with nonzero `t` is refused |
| Inferred `PressureLinearFalloffInterpolation` mapping | 4.3 | the client reads another field | `t` might not be the client's; only `t = 0` is admitted, so a mismatch shows as a refusal or as no difference |
| Boundary at the top; admission ranges | 4.2 | flight above the top | vacuum, where the client keeps 10⁻⁴ atm and below (109 mg/m³ at Hurston's top) |
| No wind map; no shielding by carriers | 4.4 | wind in the client; a ship parked in a moving carrier's hold in air | no wind; that ship feels the airflow past the carrier |
| Whole-ship aerodynamics, surfaces unused | 5.1 | always (a scope change from F0's row and F2's surface contract) | the reference model's force comes from the controller's law; F0 and F2 amended (§13) |
| Lift along local +Z | 5.3 | the client's constant axis is another | lift points the wrong way in the ship frame (the client's axis is "most likely" +Z) |
| Bézier evaluator and curve admission | 5.3 | a value between knots; a curve that fails admission | values between knots may differ from the client's; a failing curve refuses the ship |
| Induced-drag guard by cancellation | 5.3 | airspeed so low that the client's `ε` binds | the client's induced drag is smaller there; both are near zero |
| Drag bracket clamped at 0 | 5.3 | a drag curve below zero between knots | no drag instead of a small thrust |
| Gear retracted | 5.3 | a ship with its gear down in air | no gear drag (the Golem's 300 × q × 5 would be large); F7 adds gear state |
| Root part mass | 5.3 | always | accelerations use the root mass, not the loaded physics mass (as F2 §3's provisional rows) |
| Carried, unused (`stallSpeedModifier` and every unused field of §5.2) | 5.2, 5.3 | a ship whose unused fields would change the client's motion (`stallSpeedModifier` ≠ 1: none on the route) | that behaviour is missing from the reference model; a later model adds it without a format change |
| Coefficient and curve bounds | 5.3 | a record beyond them | the ship is refused at session creation |
| No torque; drag non-reversal; 2²⁴ mm/s input cap | 5.4 | always; very light ships at high speed; airspeeds above 16.8 km/s | angular control stays the records' envelope; drag cannot overshoot; force of the cap above it |
| `libm` determinism; rounding rows | 6, 7 | always | identical on both targets; results differ from the client's `f32` in the last digits |

## 13. Contracts this package amends, per PR

Each PR updates the documents whose contract it changes (review r1, finding 10).

| PR | Document | Change |
|---|---|---|
| 1 | `WP-F3-world-pack.md` §5.3 and its register row "Gravity outside grids" | rows 1–2 gain "within `R_out`"; rows 4–5 follow the client's grid rule; a zero non-inheriting grid no longer gives Zero; provenance Sourced with the citations; a note under "Amendments" |
| 1 | `WP-F3-world-pack.md` §2 (`Interpreted` models), `docs/pu/simulation-pack.md` | world schema 2: the three fields, the `Kilometres` and `Kelvin` models; the unit rows for gravity, decay and pressure become Sourced |
| 1 | `WP-F4-flight-rules.md` §2 "Numerics of a link" and its register row | the max-norm product bound replaces `‖d‖ ≤ 2⁵²`; body links as a rotating link |
| 1 | `docs/04-persistent-universe.md` §4 | PR 1's rows of §9 |
| 2 | `WP-F0-phase1-plan.md` row F5 and "Flight-model seam" ("Aerodynamics belong to the model") | the reference model's lift and drag come from the flight controller's `AerodynamicsParams` (the client's whole-ship law, flight schema 2), not from its aero surfaces |
| 2 | `WP-F2-flight-data.md` §2 ("the F5 contract") and §1's kinds | the aero surfaces stay carried and are not F5's input; flight schema 2 is added with every flight-model field (§5.2), its carried-unused list and its archive test |
| 2 | `WP-F0-phase1-plan.md` "Later: our own atmospheric flight model" | the owner's 2026-12-01 direction (§10), and that its data is already in flight schema 2 |
| 2 | `docs/pu/simulation-pack.md` | flight schema 2 |
| 2 | `docs/04-persistent-universe.md` §4 | PR 2's rows of §9 |

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f5-brief-terra.md`) | 11 (4 P1, 6 P2, 1 P3) | Revised: the body orientation tied to the host's advance-then-publish tick; the air's velocity carried into moving parent frames; an exact max-norm product bound in one `u128` product; crossings by end position to a fixed point, with chords defined; the combined boundary bound at admission; atmosphere cases, ranges and the density bound; curve admission with exact monotonicity; only `t = 0` admitted; `spin(+Z, −θ)` throughout and nonzero phases refused; contract amendments per PR and a trigger-and-consequence inventory; the speed of sound's units |
