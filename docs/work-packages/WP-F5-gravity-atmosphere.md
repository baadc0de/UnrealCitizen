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
  The simulation keeps the two labels a tick uses (`k − 1` and `k`) and only it replaces them; a query for any other
  label (`content_orientation`, `environment`, `gravity_source`) is evaluated without entering that cache, so it never
  costs the simulation a second evaluation. A host pins the label it publishes before reading its frames, so a fresh or
  restored session's first publication evaluates each body once and the next step reuses it; a restore publishes only
  at the restored tick (code review r5).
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
  - **Against the analytic spin** (code review r4). The bound above is relative to the rotation the stored q(t)
    represents. The stored q(t) is itself two normalisations (row 8) from `R_epoch R_z(−θ)`: `spin(+Z, −θ)` rounded,
    then its composition with `q_epoch` rounded. Each rounds the components to 2⁻³¹ (a vector of norm at most 2⁻³⁰),
    which turns the represented rotation by at most 2⁻²⁹ rad, so q(t) is within 2⁻²⁸ rad of the analytic rotation, and
    a body-fixed point at `|d|` lies within `(2⁻²⁸ + 3 · 2⁻³¹) |d| + √3/2 = 11 · 2⁻³¹ |d| + √3/2` s-units of its
    analytic position per spinning link (about 5.1 mm at Hurston's 1,047 km; tick 30,489 is a measured case at
    5,444,261 s-units, above the one-link 5.3 × 10⁶). The tests compare every tick of a ten-minute hold with this bound.
    `D_b` (below) keeps the stored-rotation bound: an exit's offset is the rules' own arithmetic through the stored
    q(t), which the analytic deviation does not enter.
  - Velocity: besides F4's terms, the rounded `omega` (relative 6.6 × 10⁻⁸ for Hurston) and the cross constant (below
    2⁻²⁴). At 2,000 km, where `Ωr` = 1,407.5 m/s, that is about 0.18 mm/s, once per crossing.
  - A unit test evaluates the bound per case.
- **Admission.** Content outside these bounds is refused at session creation:
  - **every body's grid is a sphere** of radius at most 2⁴⁸ µm (281,475 km), spinning or not (review r3, finding 2).
    F3 admits a body grid as a sphere up to 2⁵⁰ µm, a box or `WholeFrame`; F5 refuses the larger sphere and the other
    two shapes for a body frame, because the gravity law (§3.2), the crossings (§2.5) and the atmosphere (§4.2) all
    rely on a spherical extent with this bound. Hurston's is a 2,000 km sphere. With it, a spinning body's one-way
    reframe error `ε` is below 0.39 m, inside the crossing margin of §2.5;
  - a spinning body's period is positive and at most 2⁵³ ms (F3's range); a period of zero is a static body (§2.1);
  - **the combined boundary bound** (review r1, finding 5; review r3, finding 1). `D_b` is an admission quantity only,
    a bound on the **max-norm** of the offset an exit reframe can carry:
    - an exit happens on the first tick whose end position is beyond `r + h`;
    - that tick started at most `r + h` from the centre, so its end is at most
      `D_b = 3,600 (r + h) + ⌈ε⌉ + 2⁶⁴` s-units from it (with `r` and `h` in µm; 2⁶⁴ exceeds any one tick's
      displacement, `√3 · 2⁶³` for an `i64` velocity);
    - **`⌈ε⌉` (declared, code review r3)** is the ceiling of the whole one-way error at the band's edge,
      `ε = 3 · 2⁻³¹ · 3,600 (r + h) + √3/2` s-units, taken exactly: with `a = 3 · 3,600 (r + h) = q · 2³¹ + m`, `ε` is
      at most `q + 1` exactly when `(2³¹ − m)² ≥ 3 · 2⁶⁰`, else `q + 2`. (`⌈a ÷ 2³¹⌉ + 1` would refuse admissible
      bodies: a 2,385,094,050 µm grid at 80,000 ms with `q_epoch = (0, 57798189, 0, 1072185093)` has `⌈ε⌉` = 12,001,
      leaving its product 231,564,669 below 2⁹², and is admitted.)
    - a Euclidean bound is also a max-norm bound, so `max |dᵢ| ≤ D_b`;
    - an entry ends inside `r`.

    Admission requires `max |Ωᵢ| · D_b ≤ 2⁹²`, one exact `u128` product: `max |Ωᵢ| ≤ 2⁴⁰` and `D_b < 2⁶⁵`, so it is
    below 2¹⁰⁵. Hurston: 2,419,355 × (7.2 × 10¹⁵ + 3.6 × 10⁹ + 1.4 × 10⁶ + 2⁶⁴) < 2⁸⁶. **No Euclidean comparison
    against `D_b` is ever made at run time:** an exit's reframe is accepted or refused by the link's own exact
    max-norm check (§2.4), whatever placed the entity where it is;
  - sibling body grids in one parent are disjoint: `|c₁ − c₂| > r₁ + r₂ + 2h`, checked exactly, per axis first and then
    in `i128` squares, as F3 §5.3 contains a point (the margin keeps one body's exit band out of its sibling's sphere);
  - **a nested body grid lies inside its parent body's grid** (review r2, finding 2): for a body frame whose nearest
    body ancestor is `P`, with `c` its centre in `P`'s frame (a static translation in `P`, which `P`'s spin carries),
    `|c| + r + h ≤ r_P`, checked the same way. Then an entity leaving the child's exit band ends, in `P`'s frame, at most
    `3,600 (|c| + r + h) + ⌈ε⌉ + 2⁶⁴ ≤ D_b(P)` from `P`'s centre (since `ε < 0.39 m < h`). So the second step of a
    two-level exit is within `P`'s bound too, and the proof covers every exit the loop of §2.5 can ask for.
- **Beyond `D_b`, only the link check decides** (review r4, finding 2). An entity can be in a body frame beyond
  `D_b`, however it got there: a create, a restore, or a stage-1 command reframe on a slowly turning body. `D_b`
  guarantees nothing there either way:
  - its exit may still pass the link's exact check (a slowly turning body, or a point near the spin axis), and then it
    commits like any exit;
  - if the check fails, the exit is **not committed**. The entity stays in the body frame, outside its grid, where the
    walk already gives it its parent's gravity source and the atmosphere is vacuum (§4.2), and the exit is tested again
    each tick.

  Both outcomes are tested.

*Amended by WP-F7 PR 1 (#111; WP-F7 §3.3 (a′)):* body admission also requires, for every body `B` and every proper
ancestor `X`, `2 · maxₓ ε(X, B) ≤ h ÷ 2` (0.5 m): the round trip of a point at the body's boundary through the links
between them stays inside half of §2.5's exit band. Exact-lattice links contribute 0. It limits a spinning grid to
about 103,000 km; Hurston's round trip is 9.679 mm. Checked at session creation
(`uc-rules/src/landing/admission.rs`); a bundle beyond it is refused.

### 2.5 Grid crossings (stage 6, rule-generated)

Gravity follows frame membership (§3.1): a ship in the star frame inside Hurston's grid sphere would walk up past the
star and get no gravity. So a body's grid decides membership, at stage 6, for every entity kind:
- **Entry.** An entity whose frame is the parent of a body frame `B` enters `B` when its end position, carried down
  `B`'s link at `q(k)` (§2.4), lies in `B`'s grid sphere (closed; F3 §5.3's containment). The test's carried position
  is the reframe's result, computed once, so an entity that enters is inside `B` by the same arithmetic.
- **Exit.** An entity in `B` leaves to `B`'s parent when its position is outside the sphere by more than
  **h = 1 m (declared)**: `|p| > r + h`, Euclidean, decided exactly (review r3, finding 1). With `b = 3,600 (r + h)`
  s-units (below 2⁶⁰ under the 2⁴⁸ µm radius bound): if any `|pᵢ| > b` the entity is outside, with no squaring;
  otherwise every `|pᵢ| ≤ b < 2⁶⁰`, so `Σ pᵢ² < 3 · 2¹²⁰` and `b²` fit `i128`, and the comparison `Σ pᵢ² > b²` is
  exact. The entry test is F3's containment, which works the same way (per axis, then squares).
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
  Each step is its own committed crossing, in that order.
  **The loop's bound** (review r4, finding 4): each phase is bounded on its own by the frame depth (16, F1's limit), so
  one tick makes at most 16 exits and then at most 16 entries. A transfer between two sibling branches (out of nine
  nested bodies, into nine others) takes 18 steps in one tick, and the implementation must not cap the two phases
  together at 16.
- **Bodies only.** Lagrange-point, station and interior grids are not crossed by this rule; quantum arrival is F6's.
- **Refusals.** A step is one ordinary `reframe` (`world.rs`), and **every denial that reframe can give refuses the
  step** (review r3, finding 3):
  - the carried position or velocity would leave the admitted range;
  - the link check fails (possible only beyond `D_b`, §2.4);
  - the final body angular rate exceeds `ANGULAR_MAX` (`world.rs`'s reframe checks it after the carry; review r4,
    finding 3);
  - the depth limit: a ship whose own subtree (ships carried in its frame) would make the tree deeper than 16;
  - an exhausted counter: the entity's membership epoch, or its own frame's epoch, cannot increment.

  A refused step changes nothing: neither epoch moves. An entity whose walk is `OutOfRange` (§3.1) **skips** stage 6
  that tick: no step is tried.

  Each step commits on its own; **the loop stops at the first refused step**, keeping every step already committed,
  and the next tick tries again from there. In a two-level exit whose second step is refused, the entity stays in the
  parent body's frame, outside its grid, with one crossing committed. A carrier refused entry by the depth limit stays
  in the body's parent frame, inside the grid sphere, and so gets no body gravity until it can enter.
- **What is guaranteed: membership by end state** (review r1, finding 4; review r2, finding 2). After stage 6 of every
  tick, for every entity that was not skipped (an `OutOfRange` walk) and none of whose steps was refused:
  - its frame is the one the rules above give for its **end position** (with the exit margin's hysteresis);
  - every frame change stage 6 made for it is exactly one committed crossing per level, made only where the end
    position's membership differed from its frame.

  An entity with a refused step keeps the frame of its last committed step, and a skipped entity keeps its frame; both
  are outside the guarantee until a later tick commits the rest. Each refusal path, and the skip, is tested.
- **Endpoint sampling is a declared policy** (review r2, finding 3). Crossings are decided on end positions, never on
  the path within a tick:
  - **A chord within one tick** (outside → through the sphere → outside, both endpoints outside) is **intentionally
    ignored**: it changes no membership and commits nothing. A swept rule would instead commit an entry and an exit:
    two membership-epoch increments, and the reframe algebra applied twice, whose roundings can change the quantised
    position, velocity, orientation and rates (up to about 2.8 mm and 0.18 mm/s per crossing at Hurston's grid edge,
    §2.4). It would also apply the body's gravity for the part of the tick inside the grid, which this rule never does.
    So the policy is not equivalent to path detection; it is declared, with a register row. On the route it changes
    nothing in practice: Hurston's gravity is zero beyond 1,080 km, inside the grid's 2,000 km edge.
  - **A fast entry or exit** (one tick from far outside to inside, or from inside to far beyond `r + h`) commits its
    crossing on that tick, because only the end position decides.
  - PR 1 amends F0's F5 acceptance to say so (§13).
  - **Gravity lags by one tick at most:** an entity that enters at stage 6 of tick `k` is sampled with the body's
    gravity from tick `k + 1`. At Hurston's grid edge that gravity is zero anyway (§3.2).
  - **F6's arrival** commits its own frame change and does not rely on this rule.
- **Commit.** Each crossing is an ordinary reframe (F1, F4's `carry`):
  - the membership epoch increments, and a ship's own frame follows with its epoch;
  - an entry always passes the link check (it ends inside `r`), and an exit within `D_b` always passes it (§2.4);
    beyond `D_b` the link's exact check alone decides, and a failed exit is not committed;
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
- *Amended by WP-F8 PR 2 (#107; WP-F8 §5.1):* **a ship frame** whose `interior` grid has a nonzero, non-inheriting
  gravity is the source over the whole ship frame (no extent test: row 4 with the frame as its extent), checked before
  rows 1–7 at each step of the walk. It is skipped for a walker in a ship frame whose stage-2 snapshot meets the exit
  condition (whether or not an exit follows), so gravity follows geometric containment (`World::sample` and
  `World::walk`, `uc-rules/src/world.rs`; the public `World::gravity_source` never skips). An environment frame's own `interior` grid likewise (box or whole frame; WP-F4 §6 as
  amended by WP-F8 PR 1).
- **Rows 1 and 2 are Declared.** They treat the planet's gravity as the body grid's own gravity, and beyond `R_out`
  (where the client's planet gravity is zero) they pass to the parent, as the client does for a grid with no gravity of
  its own. On the route the parent (the star) has none, so the result is zero either way. Register row.
- **Row 7 is Declared:** the system root has no gravity (no data gives it any).
- **Not a limit: `fInteriorGridRadius`.** It is the planet frame's grid (F3's body grid), not a limit on gravity in the
  client. `Content::new` therefore requires `R_out ≤` the body grid's radius, so the walk never cuts the law short.
  Hurston: 1,080 km against 2,000 km.
- **Authored grid gravity is bounded** (review r3, finding 4). F3's grid vector is an unrestricted `[i64; 3]`.
  `Content::new` refuses any component above 2³⁰ µm/s² (1,073 m/s²) in magnitude; the hangars hold 9.81 m/s². A
  vector of at most `√3 · 2³⁰` rotated down at most 16 links, each a quantised matrix of spectral norm at most
  `1 + 3 · 2⁻³¹` adding at most `√3/2` of rounding, stays below 2³¹. So every gravity vector in a sample fits row F5-4's
  bound and `Environment.gravity`'s `i64`, with no check needed at run time. The body law is bounded the same way
  (`|g₀| ≤ 2³⁰`, §3.2).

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

**Integer form** (no `f64`; rows F5-1 to F5-3). The walk reaches a `Body` source only for a position inside the body's
grid sphere (F3's containment: per axis, then squares), so every s-unit component `sᵢ` is at most `3,600 · 2⁴⁸` < 2⁶⁰
(§2.4's sphere requirement; review r3, finding 2).
1. **The region, in s-units, before any rounding:** `Σ sᵢ²` (below 3 · 2¹²⁰) against `(3,600 r₁)²` and
   `(3,600 R_out)²`, exactly, in `i128`. Beyond `R_out` the magnitude is 0 and nothing else is computed (and §3.1's
   row 2 passes the walk on).
2. **The radius, from the same norm, rounded once** (review r4, finding 1). `S = Σ sᵢ²` is already exact.
   `ρ_s = ⌊√S⌋` in s-units (`u128::isqrt`), then the radius in µm `r̂ = ⌊(ρ_s + 1,800) ÷ 3,600⌋`. Because 3,600 is an
   integer, that equals `⌊√S ÷ 3,600 + ½⌋`: the exact radius rounded once (half up), never through rounded components.
3. **The magnitude.** `g₀` in the first region. In the second, the interpolation radius is clamped,
   `r_c = clamp(r̂, r₁, R_out)`, then `g = round(g₀ · (R_out − r_c)² ÷ (R_out − r₁)²)`, half away. So the falloff factor
   lies in [0, 1] and `|g| ≤ |g₀|`, whatever the rounding. At `r_c = r₁` it gives exactly `g₀`: the law is continuous in
   the integers too.
4. **The direction, in s-units:** each component `round(g · sᵢ ÷ ρ_s)`, half away, zero at `ρ_s = 0`. The
   components are never rounded to µm first.

All in µm, s-units and µm/s², from the `si` values. Gravity uses rows F5-1 (the square root of the exact norm), F5-2
(the one rounding to µm) and F5-3; it never rounds a position component to µm.

**Accuracy budget.**
- **The radius:** `r̂` is within `½ + 1/3,600` µm of the exact radius (the floor square root, then one rounding), and
  the clamp only moves it toward the exact value's region.
- **The magnitude:** in the falloff, the law's slope is at most `2 |g₀| ÷ (R_out − r₁)` per µm, so its error is at
  most `|g₀| (1 + 2/3,600) ÷ (R_out − r₁) + ½` µm/s². For Hurston (`R_out − r₁` = 70 km) that is below 1 µm/s². In a
  thin shell it is large: with `r₁` = 4 µm and `R_out` = 5 µm it can reach about `|g₀|`. That is the lattice's
  limit, stated and tested, and it never exceeds `|g₀|`. In the constant region the magnitude is exact.
- **The direction:** each component is within `|g| ÷ ρ_s + ½` µm/s² of `g · sᵢ ÷ √S`. That is strictly below 1 µm/s²
  when `ρ_s > 2 |g|` s-units (for Hurston, beyond about 5.45 mm from the centre; review r5, finding 6). Closer in, the
  bound itself is the guarantee: with `g = 15` at (19, 11, 0) s-units, `ρ_s = 21` and the x component is 14 against the
  exact 12.98, within `15/21 + ½`.

**Bounds** (admission): `|g₀| ≤ 2³⁰` µm/s² and `R_out ≤ 2⁴⁸` µm, so `g₀ · (R_out − r_c)² < 2¹²⁶` and
`g · sᵢ < 2⁹⁰`.

**The thin-shell test** (review r4, finding 1). A synthetic body with `r₁` = 4 µm and `R_out` = 5 µm, sampled at
(3.4, 2.4, 0) µm = (12,240, 8,640, 0) s-units:
- `S` = 224,467,200, so the falloff region; `ρ_s` = 14,982, so `r̂ = 4` and `r_c = 4`;
- the magnitude is exactly `g₀`, not the `4 g₀` that component rounding gave;
- it is within the budget of the exact `g₀ (5 − 4.1617)² = 0.703 g₀`.

Its direction is checked against the exact unit vector within the budget, on both targets.

**What it settles downstream.**
- **F7:** touchdown and the whole Lorville approach are below 10 km, so they see exactly `g₀`.
- **F6:** a ship dropping out of quantum at 1,050 km meets 1.802 m/s², which every route ship bears in any orientation:
  its smallest thrust limit is the C2's backward 5.73 m/s².

### 3.3 Hover and the hold under gravity

F4's control law already holds exactly when the ship can bear gravity in its current orientation (the exact gravity
test). F5 changes nothing in it for gravity alone; PR 2 adds the aero term (§5.4). With F5's gravity:
- every route ship hovers level on Hurston (body +Z along the local radial) and at identity orientation in the hangars:
  the +Z limits are 75.70 (Golem), 44.24 (C2) and 66.94 (Gladius) m/s², F2 §3, against 9.81. At identity orientation
  in Hurston's frame above Lorville, which leans about 35° (Lorville's latitude), 7.38 m/s² falls on body −X: the
  Golem bears it, while the C2 and the Gladius, whose −X limits are smaller, are refused the hold by the exact gravity
  test and move (§8; code review r2–r3);
- `hover` and `hover_if_turned` answer from the thrust records;
- during a hold the actuation summary reports the compensating thrust (F4 §4).

## 4. The atmosphere

### 4.1 Which atmosphere an entity is in (Declared)

- The sample's atmosphere is that of the **nearest body frame among the entity's ancestors**, whatever grids or
  interiors lie between. The Lorville XL top hangar, open to the sky, is in Hurston's atmosphere.
- An entity with no body ancestor (Green Glade, its hangar, L1, the star) is in **vacuum** for flight. Pressurised
  rooms and their life-support atmospheres are not aerodynamics, and stay out of F5.
- The altitude is the client's (§4.2), from the walk's position in the body frame.
- **Ancestry selects the body; position decides the air** (review r2, finding 1). An entity can be far from its body
  while still below it in the frame tree: after a refused exit, or in a ship frame whose carrier is far away. So
  before any squaring, the sample rejects positions outside the body's atmosphere sphere per axis (§4.2, step 1), and
  gives them the vacuum.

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
  in µm; then, in binary64 and in this order, `top_m = top_µm ÷ 1,000,000.0`, `H = top_m ÷ libm::log(p₀ ÷ 1e-4)`,
  and the surface density `ρ₀ = (p₀ × 101,325.0) ÷ (287.058 × T_base)`.
  Both must be finite and positive, else the content is refused (they are, under the ranges below).
- **Per sample:**
  1. **Per-axis rejection, before any squaring.** The walk's position `p` in the body frame, in s-units (admitted:
     `|pᵢ| < 2⁸⁶`). If the walk to the body frame was `OutOfRange`, or any `|pᵢ| > 3,600 · R_out` (an exact `i128`
     comparison; `R_out ≤ 2⁴⁸` µm, so the bound is below 2⁶⁰), the sample is the **vacuum**: density 0,
     `in_atmosphere` false, wind 0, and nothing else is computed.
  2. **The sphere, in s-units, before any rounding** (review r3, finding 8). Otherwise each `|pᵢ| ≤ 3,600 · R_out`
     < 2⁶⁰, so `Σ pᵢ²` (below 3 · 2¹²⁰) and `(3,600 · R_out)²` fit `i128`. If `Σ pᵢ² > (3,600 · R_out)²`: the vacuum,
     as in step 1. The sphere of radius `R_out = R + top` is the atmosphere's, and the boundary is the same in every
     direction.
  3. Only inside it: the radius from the same s-unit norm, rounded once to µm as §3.2 step 2 does (rows F5-1, F5-2),
     then `r̂ = min(r̂, R_out)`.
  4. `h` from the integer µm altitude (`r̂ − R`, floored at 0; the offset is 0), converted exactly. Here `h ≤ top`.
  5. in binary64, `h_m = h_µm ÷ 1,000,000.0` and `ρ_mg = (ρ₀ × libm::exp(−(h_m ÷ H))) × 1,000,000.0`, rounded half
     away once (`libm::round`) to mg/m³; `in_atmosphere` true.
  6. Only now the air's velocity (§4.4).

  The operation order is fixed as written. **Tests:**
  - an entity restored in Hurston's frame at 2⁸⁰ s-units;
  - one s-unit beyond `3,600 · R_out` on one axis only;
  - the off-axis point `(R_out, 1, 0)` µm in s-units, whose per-axis test passes but whose squared distance is beyond
    the sphere: vacuum, as on the axis;
  - a Golem in the frame of a C2 that is 10⁵ km from Hurston but still below it in the frame tree.

  Each gives the vacuum without overflow, on both targets (a witness line).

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

- **The density bound.** `ρ ≤ ρ₀ ≤ 1,000 × 101,325 ÷ (287.058 × 1)` = 352,977.447066… kg/m³ (review r10, finding
  2), which F5-10 gives as 352,977,447,066 mg/m³, below 2⁴⁰ (row F5-10). The bound is reached, and admitted, at the
  1,000 atm, 1 K surface, and that fixture asserts the value. Hurston uses 983,072 mg/m³.
- **Finite intermediates.** `H` is finite and positive by the pressure and height ranges. `exp` of a value in
  `[−top ÷ H, 0]` = `[−ln(p₀ ÷ 10⁻⁴), 0]` lies in `[10⁻⁴ ÷ p₀, 1]`. No `f64` intermediate can be infinite or NaN.
- **Tests** (review r11, finding 3):
  - **the pressure floor:** no `F32` is exactly 10⁻⁴ atm, so the fixtures use the adjacent raw bits: `0x38D1B717`
    (just below 10⁻⁴) is **refused**, and `0x38D1B718` (just above) is **admitted**;
  - **`T_base`** at 1 K admitted, and the float just below refused;
  - **zero atmosphere height with a positive pressure** is **refused** (the admission table's "Refused" row);
  - **zero pressure with a positive height** is an airless body: admitted, and every sample is the vacuum;
  - **`t`** at the smallest positive float refused; **`Bar` and `Pascals`** on a body with an atmosphere refused;
  - the density bound at the admitted extremes (352,977,447,066 mg/m³ at the datum of a 1,000 atm, 1 K body).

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
- **The decoded version is kept** (review r6, finding 5). Today the decoder checks a section's wire schema against
  `Kind::schema()`, the decoded `Section` carries only `id` and `body`, and `Content::checked` reconstructs the version
  from the kind. Once a reader accepts two schemas of one kind, that would label an old section as the new one. So F5
  (PR 1, in F2's format) gives `Section` a `schema: u32` field, set from the wire after the decoder has checked that
  `(kind, schema)` is a pair it knows. Requirements are checked against that field, never against `Kind::schema()`,
  which becomes the writer's current version only. The same applies to flight schema 2 (PR 2).
- **Its test:** a schema-1 world section with no bodies (so no missing body field could reveal its version) decodes,
  re-encodes to the same digest, and is refused at session creation under F5's rules, with the section and its schema
  named. A schema-2 world with the same frames is admitted.
- **Tests:** the `Interpreted` model table gains `Kilometres` and `Kelvin`. The archive test, the parser fixtures and
  F3 §7's cross-target extraction cover the new fields.

### 4.4 The air's velocity in the entity's frame (review r1, finding 2)

**No wind (Declared).** The air is at rest in the body frame. The body pivot binds a wind map (N7), recorded and unused
in Phase 1. Register row.

**Wind in the sample is the air's velocity in the entity's parent frame**, which is not zero when that frame moves
relative to the body. A ship parked in a carrier's frame while the carrier flies through the air has airspeed. So stage
2 computes, from the stage-1 snapshot, and only for a position §4.2's steps 1–3 found inside the atmosphere sphere:
1. the entity's position carried **up** from its parent frame `P` to its nearest body frame `B` (the walk already does
   this, link by link);
2. that point, with **zero velocity** in `B`, carried **down** from `B` to `P` with F4's link algebra (`Link::down`:
   each ship link subtracts its `v_s` and its `Ω_s × (r' − p_s)` and rotates by `R_sᵀ`; content links rotate only);
3. the resulting velocity, in v-units in `P`, is `Environment.wind`.

- **Exact where it can be:** when every link between `B` and `P` is a content link (the city, the hangar), the result
  is exactly zero, because content links below a body carry no motion.
- **Error:** F4's recurrence for a down path (rows 9, F5-12), stated per case in the tests.
- **Bounds:** the down path is F4's `carry`, with the same per-link admission (the product bound of §2.4) and
  intermediate velocities up to 2⁶⁶ v-units. **The final step is checked** (review r3, finding 4): each component of
  the resulting velocity must fit `i64`.
- **The fallback.** A carry the link check refuses, and a result that does not fit `i64`, both give the **atmospheric
  vacuum** for that entity on that tick: density 0, `in_atmosphere` false, wind 0. **Gravity is kept:** it was sampled
  independently (§3.1), from a walk of positions only. So the entity is still held by gravity, but sees no air.
  Deterministic, and tested (a carrier at an extreme velocity, a link at the product bound plus one).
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

**Where the fields are.** The client's flight controller reads its ship data from the controller, its thrusters, the
records they reference and the hull, whose layouts it declares field by field. The extraction follows those layouts, cited by structure:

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

**What schema 2 carries: the exhaustive inventory** (review r2, finding 4). Appendix A lists every leaf field of the four
record types the flight model reads, recursively:
- the controller's `IFCSParams`;
- its `AeroSurface` entries;
- each fitted thruster's `SCItemThrusterParams`;
- the `CapacitorAssignmentInputOutputDef` records the afterburner references.

The leaves are taken from the cited layouts and from the DataCore record schema. Each leaf has one class:
- **S1:** already in schema 1 (F2), kept exactly as schema 1 encodes it;
- **U:** new, used by the reference model (§5.3's aerodynamics);
- **C:** carried, unused;
- **X:** not carried, with its reason;
- **Z:** checked at extraction and not stored (must be empty or a zero reference).

The reference model uses the S1 fields F4 reads, plus the U fields. **The inventory is a committed file**
(`crates/scviewer-core/src/flight_inventory.rs`, PR 2), and Appendix A is its text. Each inventory entry records its
path, its class, its type and **the source type the record schema declares at that path** (a struct, array, reference
or polymorphic member's declared type).

**The archive test** walks each record type's schema from its root and compares the walk with the inventory both ways.
**The walk's stopping rule** (review r3, finding 5):
- **X and Z paths are terminal.** The walk checks the declared source type there against the inventory's, checks a
  Z path's constraint there (an empty array; the zero reference), and does **not** descend. The target of
  `intoxicationModifierRef`, nonzero on the Golem, is therefore never walked, and neither is the unclassified element
  type of `gimbalInteractionStateOverrides`.
- **S1, U and C structs, lists and carried references expand** by the layout the inventory declares for their type:
  a `List(AeroSurface)` by `AeroSurface`'s rows, a `Ref(CapacitorAssignmentInputOutputDef)` by that record type's rows.
  A polymorphic member whose actual type differs from the declared one fails.
- **Both ways:** every schema path the walk reaches must have an entry, and every entry must be reached. A new field
  beside a terminal path, or anywhere else, therefore still fails. So a game update that adds a field cannot be silently
  dropped.

**Encoding** (review r2, finding 5). Schema 2 is schema 1's structure unchanged, plus an `ifcs` extension holding every
U and C leaf. Every U and C leaf has one of these types:

| Type | Stored as | Unit | Coordinates | Checked at extraction | Checked at decode |
|---|---|---|---|---|---|
| `Scalar(sign)` | the record's `f32` bits (`u32`), exactly; never pre-quantised | as authored, per leaf in Appendix A (s, m, m/s, m/s², deg, deg/s, deg/s², N, G, a coefficient or multiplier, standard resource units); a unit Appendix A marks as inferred is not established | — | present; finite | finite; the sign rule (`NonNeg`: `≥ 0`, and −0 allowed; `Signed`: any finite) |
| `Triple(sign)` | three `f32` bits, **in record order (x, y, z)**, never mapped to the pack frame (their axis meaning is not established, as F2 keeps the aero surfaces' orientations) | as authored | record axes | present; finite | finite; sign per component |
| `Pair(sign)` | two `f32` bits, record order | as authored | record order | as `Triple` | as `Triple` |
| `Int(range)` | `i64` | a count | — | present; integral; in range | in range |
| `Flag` | `u8` | — | — | present | 0 or 1 |
| `Enum(table)` | `u32` code into a closed table of the DataCore enumeration's values, the table committed with its value strings | — | — | a known value, else an extraction error | code below the table's length |
| `Curve` | `use_lut` (`Flag`), then a point count (`u32`, at most 63) and `(x, y)` `f32` bits per point, in record order; empty allowed | x and y as authored (per curve in Appendix A where known) | — | present; finite; ≤ 63 points | finite; count ≤ 63 |
| `Name` | a UTF-8 string, as authored (a part name) | — | — | present | valid UTF-8 |
| `Ref(T)` | the referenced record's leaves inline, as type `T` of Appendix A, with its GUID string for audit; never a bare GUID | — | — | resolves; its leaves as their types | its leaves as their types |
| `List(T)` | a count (`u32`), then the items | — | — | each item as `T` | each item as `T` |

- **Why the raw bits.** Unused fields keep the source value exactly, so a later model chooses its own fixed-point
  units without a format change. And the decoder can check finiteness and sign on its own from the bits, which a
  quantised integer would not allow.
- **What only extraction can check:** that a field exists in the record, that a reference resolves, the Z
  constraints, and an `Int`'s integrality. **The decoder** checks everything in its column, plus F2's container rules
  (no trailing bytes, the BLAKE3 digests).
- **Units** are documentation for C fields: neither side can check them.
- **The U fields** (§5.3's coefficients and curves) are converted by `uc-rules` at session creation, from their bits
  to ppm, half away (row F5-9). §5.3's admission then applies to those ppm values. The S1 fields keep F2's fixed-point
  units and its pack-frame mapping.
- Each leaf keeps its record path, and nothing is defaulted: a missing leaf is an error naming the ship and the path.

**Who changes what:** the writer (`scviewer-core/src/flight_data.rs`), the inventory, and `uc-pack/src/flight.rs` gain
the schema. Prep re-writes the three ships' packs, the prepared records and their digests.

**Requirements:** the reference model (and the substitute) require `(flight, 2)` instead of `(flight, 1)`. A schema-1
pack is refused before play. The reference model's tag becomes `REF` version 2, so its checkpoints and rules identity
change.

**The tag changes vacuum witnesses too** (review r6, finding 4). Every live ship encodes its model's tag, and
`World::state_hash` hashes that encoding (`encoding.rs`, `world.rs`). So every reference-model witness containing a
ship gets a new expected hash in PR 2, even where its motion is identical. PR 2 therefore:
- re-baselines the affected reference-model witnesses (WP-N2: each changed baseline reviewed with the rule change),
  each against the right earlier run (review r7, finding 4):
  - **cases whose only change in PR 2 is the tag**, including PR 1's new cases and its updated `rotating` (whose
    third body moved in PR 1, so it no longer matches F4 from tick 2): compared tick by tick against **the reviewed
    PR 1 run**;
  - **vacuum fixtures unchanged since F4**: compared against PR 1's run and also **directly against F4's**;
  - **each tag-only tick is compared byte for byte** (review r8, finding 4). In both canonical world encodings
    (the registry encoding `World::state_hash` hashes), the test checks that every ship's model tag field holds
    the expected value (`REF` version 1 in the earlier run, `REF` version 2 in PR 2), normalises those fields to one
    value, and then requires every remaining byte to be equal. A difference anywhere else, a membership epoch for
    example, fails even when poses and velocities match;
  - **every receipt** is compared too, and must be equal;
  - so the only difference allowed is the tag, and it is checked directly, not inferred from the hashes;
  - **cases whose motion changes in atmosphere** (any PR 1 case that flies through air, such as `grid-crossing`'s
    leg from 1,050 km, inside Hurston's 1,080 km atmosphere) get **their own expected results**, reviewed as new
    behaviour, not compared.

The `rotating` case's update for the new link rule stays in PR 1 (§8).

**Tests.**
- **The archive test:**
  - the inventory comparison, both ways, for the three ships' records and their thrusters' and capacitor records;
  - **equality by encoding** (review r3, finding 6), each against an independent reading of the record:
    - **S1** leaves equal an independent reimplementation of F2's conversion (its fixed-point unit, half-away rounding
      from the `f32` widened to `f64`, and its pack-frame mapping), as F2's own archive test does;
    - the floating parts of **U and C** leaves (`Scalar`, `Triple`, `Pair`, curve points) equal the record's `f32`
      bits exactly;
    - the rest through their declared mappings: an `Int` its integer, a `Flag` the record's boolean, an `Enum` code
      whose committed string is the record's value, a `Name` its string, a `Ref` its GUID and then its leaves by these
      same rules, a `List` its count and then each item;
    - a synthetic S1 value that F2's quantisation changes (`scmSpeed` = 203.0004 m/s stored as 203,000 mm/s) passes
      against the F2 conversion and would fail a raw-bits comparison, which shows the two rules are not mixed;
  - the X and Z leaves listed with their reasons.
- **Cross-target:** the decode re-encodes to equal section digests (F2 §2's exit, extended).
- **Unused fields:** C leaves round-trip bit for bit, including −0.0 and a subnormal. Changing one C leaf changes the
  section digest but no rules outcome: the reference model's corpus is unchanged under it.
- **Malformed input at extraction:** a missing leaf; an unclassified leaf in a synthetic schema; a non-finite source
  float; an unknown enumeration value; a nonzero `modifiers` reference; a non-empty `gimbalInteractionStateOverrides`;
  a curve of 64 points; an unresolved reference.
- **Malformed input at decode:** NaN and infinity bits; a negative `NonNeg` value; a flag of 2; an enumeration code at
  the table's length; a curve count of 64; a truncated extension; invalid UTF-8.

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

**Amended by WP-F6 PR 2** (WP-F6 §7.3, §12 "The frozen baselines"):
- **§2.5, §3.1:** stage 2 (the sample) and stage 6 (F5's crossings) skip a ship in Transit; on a leg's last tick its
  arrival or drop-out replaces F5's step for that ship, and F5's loop applies from the next tick. `World::environment`
  answers the vacuum for a ship in Transit without computing anything. A ship settled by an `index = 0` Abort skips
  stages 2–6 for its tick.
- **§5.2's re-baseline:** registry encoding 4 adds each ship's quantum state, so the frozen comparison projects each
  tick's encoding to encoding 3 first (`uc_rules::encoding::project_v3`, test-only, which asserts every ship's quantum
  state is the created one), then normalises the tags, then hashes, against the same frozen files. WP-F6's cases are
  classified (`NEW_IN_F6`); WP-F6 PR 1's merged run is frozen as `f6-pr1-reference.json` and `f6-pr1-substitute.json`,
  and every other case equals it byte for byte after the projection.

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
   - **at `x` equal to any knot's x, that knot's stored y**, decided before any segment is chosen (review r11,
     finding 1). Bisection never approaches a knot from inside a segment, so an authored knot value is returned
     exactly;
   - otherwise `x` lies **strictly between** two adjacent knots, and the cubic Bézier `(knot_k, out_k, in_{k+1},
     knot_{k+1})` of that segment is used. Its parameter is found by bisection on its x component, **every step
     decided by the exact sign** of `x(t) − x` (review r12, finding 1; review r13, finding 1). No floating
     tolerance ends or steers the search:
     - the control points' x values are the curve's admitted ppm integers (§5.2, row F5-9), each midpoint `t` is a
       dyadic rational, and the query `x` is a binary64 value. So `x(t) − x`, scaled by a known power of two and
       10⁶, is an integer, and its sign is computed exactly in 256-bit integers (§5.4);
     - **exactly zero:** the y at `t` is returned at once;
     - otherwise the half that keeps the root is kept (a negative sign raises `lo`, a positive one lowers `hi`);
     - after **50** steps without an exact zero, the y at the final midpoint is returned.

     Fifty steps leave a bracket of 2⁻⁵⁰, the parameter tolerance §8 requires; the returned midpoint is within
     2⁻⁵¹ of the root. **Equality is detected only at a tested midpoint** (review r14, finding 2): a root that
     falls on one of the up to 50 midpoints is returned exactly, and every other root, dyadic or not, gets the
     final midpoint's bound. The segment (0, −1), (1, −1), (0, 1), (1, 1), where `x(t) = 0.5 + 4(t − 0.5)³`,
     returns y = 0 at x = 0.5 on the first midpoint. A dyadic root deeper than the tested midpoints gets the
     bound: on the linear segment with x controls (0, ¼, ½, ¾), the query `3 · 2⁻⁵⁴` has its root at
     `t = 2⁻⁵²`, and the search returns `t = 2⁻⁵¹`, within 2⁻⁵¹ of it. A root at a non-dyadic parameter is
     approached to the same tolerance: the segment (7/16, −1), (5/8, 0), (1/4, 1), (1, 2), where
     `x(t) = 1/2 + (3t − 1)³/16` and `y(t) = 3t − 1`, has its root at `t = 1/3`. A floating tolerance stopped there
     at step 15, at `t = 0.333343505859375`, and gave a lift of +31 v-units. The exact rule returns
     `t = 0.3333333333333335` and `y ≈ 4.4 × 10⁻¹⁶`, so the lift rounds to 0.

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
5 × 10¹³ Pa; `|C_L|` at most 2.1 × 10⁵; the lift acceleration below 2¹⁰⁷ µm/s² (1.6 × 10³²); and induced drag at most about 10⁴⁴ N (with the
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
- **Zero in vacuum:** with `density = 0`, `a_b` is exactly zero. Every vacuum behaviour F4 tests (R1–R7, creep,
  contact, the corpus's poses, velocities, actuation and receipts) is unchanged. The corpus hashes change only through
  the model tag, and PR 2 re-baselines them with that comparison (§5.2).
- **Linear only:** the client's lift and drag are forces without torque. The envelope controller has no inertia (F0
  decision 3), so angular control stays the records' rate envelope.
- **Drag never reverses the airflow** (Declared; review r5, finding 3). The drag term's change of velocity, per body
  axis, after its rounding to µm/s² (v-units per tick), is clamped against the **original lattice airflow** `u_i` in
  v-units, never the mm/s value the force was computed from: it has the sign opposite `u_i` or is zero, and its
  magnitude is at most `|u_i|`. Rounding the input cannot make it reverse: `u_i` = +30,001 v-units is 1 mm/s (60,000
  v-units) for the force, and the drag change is clamped to −30,001. Lift is not clamped.
- **The guarantee is on the body axes only** (review r6, finding 1). The clamp acts per body axis, so where it binds on
  some axes and not others it changes the direction of the drag impulse before the integrator rotates it into the
  parent frame (row 7). The parent-frame airflow can then reverse, by much more than a rounding quantum, and F5 claims
  no bound on that. Example (tested): at 30° yaw, a parent airflow of (41,962, 47,321, 0) v-units is (60,001, 20,000, 0)
  in body axes and (1, 0, 0) mm/s for the force; drag strong enough to stop body X leaves body Y untouched, and the
  parent velocity ends at about (−10,000, 17,321, 0). With an axis-aligned orientation, the body-axis guarantee is the
  parent's.
- **Input and output bounds:**
  - the airspeed input is `u` (velocity minus wind, §4.4) rounded half away to mm/s (row F5-7), capped at 2²⁴ mm/s
    (16.8 km/s) by F4's never-overshooting cap; above the cap, the force is that of the cap;
  - each output component follows the evaluation order below and is saturated at ±2⁴⁰ (row F5-8).
- **Actuation:** the applied fraction includes the aero compensation.
- **Capabilities** are unchanged: at zero airspeed there is no aero force, so `hover` remains the gravity test, and
  `min_flying_speed` stays zero.

**Evaluation: the one order** (`f64` under §6's contract; review r6, finding 2). Once per asset, the coefficients and
curve points from their ppm integers, and the mass in kg from grams. Per tick in atmosphere, in this order:
1. the lattice airflow `u` (v-units, body axes, `i128`, row 6), then its mm/s form (half away, capped; row F5-7);
2.–6. **in binary64, exactly these expressions, each operation in the order written** (left to right within an
   expression; review r10, finding 1), **with one exception: inside a curve segment, every comparison of `x` is an
   exact rational comparison made from the curve's original admitted ppm integers, never from their binary64
   conversions** (the curve item below; review r14, finding 1). Binary64 is used for a curve only to compare `x`
   with its knots and to evaluate `B_y`. F5-8 and the per-step oracle both follow this:
   - **conversions,** each a division and never a multiplication by a reciprocal: a ppm integer `c` is
     `c as f64 ÷ 1,000,000.0`; the mass is `m = grams as f64 ÷ 1,000.0`; the density is
     `ρ = mg as f64 ÷ 1,000,000.0`; each airflow component is `uᵢ = mmᵢ as f64 ÷ 1,000.0` (m/s). The ppm, mg/m³ and
     mm/s integers are below 2⁵³ by their admission bounds, so their conversion is exact. **The mass is not**
     (review r11, finding 2): the pack and `Envelope::decode` admit any positive `i64` number of grams, and
     `grams as f64` rounds to the nearest binary64, ties to even, above 2⁵³. The cast and the division stay as
     written; the rounding is deterministic, and it is part of the specified result. Witness: a mass of
     2⁵³ + 1 g converts to 2⁵³ g;
   - **the speed:** `s2 = (u_x × u_x + u_y × u_y) + u_z × u_z`; `q = (0.5 × ρ) × s2`; `s = libm::sqrt(s2)`;
     `ûᵢ = uᵢ ÷ s` (not reached when `s2 = 0`, §5.3);
   - **the angles:** `α = −libm::atan2(u_z, u_x)`, `β = −libm::atan2(u_y, u_x)`;
     `α̂ = clamp(α ÷ FRAC_PI_2, −1.0, 1.0)`, `β̂` likewise;
   - **a curve** at `x` (§5.3's evaluator; `x` is `|α̂|` or `|β̂|`, so `0 ≤ x ≤ 1`): its points converted as above;
     the end clamps and the knot equality first, comparing `x` with each knot's converted x in binary64; only
     strictly between two knots, in that segment, the **exact bisection** (review r13, findings 1–2):
     - **its inputs:** the segment's four control x values as their ppm integers `P₀ … P₃` (`|Pₖ| ≤ 2 × 10⁶`,
       below 2²¹, by curve admission), and `x` decoded exactly from its bits as `x = M · 2ᴱ` (`M` the integer
       significand, below 2⁵³; `E` from −1074 up);
     - **the parameter** is kept as an integer pair: after step `i` the bracket is `[lo, hi] / 2ⁱ`, starting from
       `lo = 0`, `hi = 1` at `i = 0`. Step `i` (1 to 50) doubles both and tests the midpoint `j = (lo + hi) / 2`,
       that is `t = j / 2ⁱ`, with `m = 2ⁱ − j`;
     - **the exact numerator:** `N = m³ P₀ + 3 m² j P₁ + 3 m j² P₂ + j³ P₃`, so that `x(t) = N ÷ (10⁶ · 2³ⁱ)`.
       Since `m + j = 2ⁱ`, `|N| ≤ 2³ⁱ · max |Pₖ| < 2¹⁷¹`;
     - **the exact sign** of `x(t) − x`, with `c = 3i + E`:
       - if `c ≥ 0`, the sign of `N − M · 10⁶ · 2ᶜ`. Because `x ≤ 1`, the second term is at most `10⁶ · 2³ⁱ`,
         below 2¹⁷⁰;
       - if `−75 ≤ c < 0`, the sign of `N · 2⁻ᶜ − M · 10⁶`, with `|N · 2⁻ᶜ| < 2²⁴⁶` and `M · 10⁶ < 2⁷³`;
       - if `c < −75`, `M · 10⁶ < 2⁷³ < 2⁻ᶜ⁻²`, so the sign is that of `N` when `N ≠ 0`, and that of `−M` (zero
         for `x = 0`) when `N = 0`.

       Every value fits a **256-bit signed integer** (four 64-bit limbs); no floating-point operation is involved;
     - **zero:** the value is `B_y(j / 2ⁱ)`, returned at once; **negative:** `lo = j`; **positive:** `hi = j`;
     - **after step 50** with no zero: the value is `B_y(t)` at `t = (lo + hi) / 2⁵¹`.

     `t = j / 2ⁱ` with `i ≤ 51` and `0 < j < 2ⁱ` is exact in binary64, so `B_y` is evaluated at exactly the
     parameter the integers name. `B_y(t)`, with `n = 1.0 − t` (exact), is `((b₀ × y₀ + b₁ × y₁) + b₂ × y₂) +
     b₃ × y₃`, with `b₀ = n × n × n`, `b₁ = 3.0 × (n × n × t)`, `b₂ = 3.0 × (n × t × t)`, `b₃ = t × t × t`, summed
     left to right, the y values converted as above;
     - **why 50:** each step halves the bracket, so 50 steps reach 2⁻⁵⁰, the parameter tolerance §8 requires. The
       root lies in the final bracket, and its midpoint is within 2⁻⁵¹ of it;
     - **no rounding bound remains:** the earlier tolerance `e = 2⁻⁴⁹ S` is gone (review r13, finding 2). The
       decision is exact, and the only floating-point work is `B_y` at the chosen dyadic parameter. An
       implementation may add a floating filter for speed only if a filter that cannot prove the sign defers to
       this exact computation, so that the result is always the exact rule's;
     - **knots in binary64 are enough** (review r14, finding 2): each knot's binary64 value is the nearest
       representable value to its exact ppm value, so a binary64 query strictly between two adjacent binary64
       knots is also strictly between their exact values. The bisection's root therefore always lies inside the
       segment;
   - **the coefficients:** `σ = 1.0` if `α̂ > 0`, `−1.0` if `α̂ < 0`, `0.0` otherwise;
     `C_L = ((libm::cos(α) × libm::cos(β)) × baseLift + (σ × P) × maxPitchLift) + Y × maxYawLift`;
     `L = (C_L × q) × liftMultiplier`; `cl = C_L × liftMultiplier`;
     `induced = ((cl × cl) × q) ÷ (k × k)`;
     `bracket = max(((baseDrag × q + induced) + (P_d × maxPitchDrag) × q) + (Y_d × maxYawDrag) × q, 0.0)`;
     `D = bracket × dragMultiplier`;
   - **the mass conversion (step 6),** per term and per body axis: the lift acceleration along +Z
     `ℓ_z = (L ÷ m) × 1,000,000.0` (zero on X and Y), and the drag acceleration
     `δᵢ = −(((D ÷ m) × 1,000,000.0) × ûᵢ)`, both in µm/s² (v-units per tick);
7. **each term rounded on its own,** half away from zero in `f64` (`libm::round`), then converted to an integer
   **saturating** (review r7, finding 3): the drag term to `i128` (`f64 as i128` saturates, and no NaN can occur by
   §5.3's bounds) and the lift term to `i128` the same way, **with no clamp of its own** (review r8, finding 1). By
   §5.3's bounds (a mass of at least 1 g) the rounded lift is below 2¹⁰⁷ µm/s² (review r9, finding 2), so its
   conversion never saturates. The admitted extreme comes close: 1,000 atm at 1 K, a 1 g ship, an airflow of
   `(2²⁴ − 1, 0, −1)` mm/s, base lift, both maximum lift coefficients and `liftMultiplier` at 10⁴, and both lift
   curves constant at 10 give `C_L` near 210,000 and a lift of 1.04322 × 10³² µm/s². An admitted extreme can make the
   drag term about 5 × 10⁴⁴ µm/s², beyond `i128`, before the clamp brings it back;
8. **the drag clamp, signed:** if `uᵢ > 0`, `δᵢ = clamp(δᵢ, −uᵢ, 0)`; if `uᵢ < 0`, `δᵢ = clamp(δᵢ, 0, −uᵢ)`; if
   `uᵢ = 0`, `δᵢ = 0`. `uᵢ` is below 2⁶⁵ in magnitude, so `−uᵢ` is exact, and no absolute value of `i128::MIN` is
   ever taken;
9. **the sum** `a_b,ᵢ = ℓᵢ + δᵢ`, exact in `i128` (lift below 2¹⁰⁷, the clamped drag below 2⁶⁶). Clamping lift
   before this sum could reverse its sign against the drag; this order never does;
10. **the saturation** at ±2⁴⁰ per component.

This order is row F5-8, the only evaluation. **The per-step canonical witnesses** (the drag and lift cases, the
half-mm/s cases, the mixed witness, the extremes) reproduce it **bit for bit** (review r9, finding 1). Their oracle
is independent code, but it performs steps 2–6 as the same binary64 operations, in the same order, each rounded as
IEEE-754 rounds it (for example `q ÷ m × 10⁶`, as F5-8 evaluates it, not the exact quotient), and then applies
steps 7–10 as written. An exact-arithmetic oracle would reject a correct result. **The one exception is the curve
bisection** (review r14, finding 1): there the oracle, like F5-8, decides every interior comparison of `x` exactly,
as a rational comparison from the original ppm integers, and uses binary64 only for the knot comparisons and for
`B_y` at the chosen dyadic parameter. An oracle that converted the control points to binary64 first and then
compared exactly would find a different root (§8's witness gives −9 v-units against the correct 0). **Witness:** a 5 g ship moving
straight up with a lattice airflow of 28,147,497,671,065,600 v-units, at 1 kg/m³, `C_L` = 1, base drag 1, and unit
multipliers and induced-drag factor. At the airspeed cap exact arithmetic makes the lift equal to that airflow,
and the signed drag clamp cancels it to 0. The binary64 sequence gives a lift of 28,147,497,671,065,596, so F5-8
gives **−4 v-units**, and the oracle must give −4 too. **The free-fall trajectory oracle does not** (review r7, finding
5): it integrates the laws with no lattice and no F5-8, so that its difference from the run measures the accumulated
lattice error against the predicted budget (§8). **Witness:** on one axis, a drag of −0.6
and a lift of +1.2 v-units round to −1 and +1, which sum to 0. Rounding their sum once would give +1; that is not
this order.

### 5.5 The substitute model

It reads the same sample: gravity as today, and density through a trivial linear damping, its own declared rule. So a
test proves that the atmosphere crosses the seam to a second model. It keeps no aerodynamics of its own, and requires
`(flight, 2)` like the reference model.

**The damping, exactly** (review r3, finding 7; review r4, finding 5; review r5, findings 1–2):
- **The velocity:** `u_air`, the air-relative velocity **in the body frame**, in v-units, as `i128`: the parent-frame
  velocity minus the sample's wind, rotated by row 6. Both are `i64`, so the difference is below 2⁶⁴, and its rotation
  below 2⁶⁵.
- **Two branches, as F4's substitute has** (`substitute.rs`: the hold test first, then the tracker):
  - **The hold branch** (F4's hold condition: every `|e_i| ≤ 1`, and the exact gravity test passes). A hold keeps the
    velocity as it is, so the airflow the damping acts on is the one the hold keeps: `w = u_air`.
    - If every `d_i` (below) is zero, the step is `Linear::Hold`, as in F4. **A ship hovering in still air holds:**
      at rest with zero wind, `w = 0`, so `d = 0`, whatever the density.
    - Otherwise (moving air: a nonzero wind, or a held velocity through air), the step is
      `Linear::Change(k + d)`. Here `k` is the hold's own compensation, `−g_b` (row 6) clamped to the box: the thrust
      the hold reports in its actuation. The integrator rotates `k + d` once (row 7) and adds `g`.
    - **The compensation's residual, bounded by projection** (review r6, finding 3; review r7, finding 2). Let `k*` be
      the exact body-frame compensation, `−Rᵀg` with the exact rotation the stored quaternion represents. The hold's
      exact gravity test passed, so `k*` lies **inside** the thrust box.
      - Row 6's request `−g_b` is within `ε ‖g‖₂ + √3/2` of `k*` (F4's one-rotation bound, `ε = 3 · 2⁻³¹`).
      - Clamping each component to the box is the Euclidean projection onto it. That projection is non-expansive and
        leaves `k*` where it is, so the clamped `k` is no farther from `k*` than the request was: the clamp only
        shortens the distance, however much it moves the request. In a tight box it can move it by a whole v-unit:
        the exact X compensation of the tilted case below is about 498,251,238.626, the request 498,251,240, and
        with an X limit of 498,251,239 the clamp moves it by one.
      - Rotating `k` back (row 7, F4's bound again), with `R k* = −g` exactly, the standalone residual `R k + g` has a
        Euclidean norm of at most `(1 + ε)(ε ‖g‖₂ + √3/2) + ε ‖g‖₂ + √3/2` v-units. The bound is kept in this
        unexpanded form (review r8, finding 3). Under §3.1's sampled-gravity bound (`‖g‖₂ < 2³¹`) it is below
        `6 · 2⁻³¹ ‖g‖₂ + √3 + 2⁻²⁷`: about 1.8 at Hurston's 9.81 m/s², and about 7.0 at an admitted grid gravity of
        `2³⁰ (1, −1, 1)`.
      - The integrator rotates `k + d` together, not `k` and `d` apart. Each rounds half away per component, so the
        integrated change differs from `(R k + g) + R d` by at most one v-unit per component, `√3` Euclidean
        (review r8, finding 2). The tilted case reaches it: `(0, 2, −2)` against `(−1, 1, −3) + (2, 0, 0)`, a
        difference of `(−1, 1, 1)`.
    - **No recovery to the deadband is claimed** (review r7, finding 1). After a moving-air step the tracker branch
      takes over, and with a tilted compensation it can settle into a cycle outside F4's hold deadband instead of
      returning to a hold. In the tilted case below, with the damping zero after the first tick and gravity fixed,
      the parent velocity reaches (−3, 3, −4) on tick 5 (the moving-air step being tick 1) and (−3, 3, −5) on
      tick 6, then alternates between them. Both are outside the deadband in
      body axes. The cycle is deterministic and bounded; the substitute is a seam-test model, and F5 states the
      behaviour rather than changing F4's tracker.
  - **The tracker branch:** `c`, F4's tracker change, gravity compensation included, each component within the box (at
    most 2⁴⁰). The airflow left after the step's thrust and gravity, in body axes, is `w = u_air + c + g_b` (below 2⁶⁶).
- **The impulse:** per axis, `d_i = −(density × w_i) ÷ 2³⁰`, truncated, in `i128`. With density at most 2⁴⁰ mg/m³
  (§4.2) the product is below 2¹⁰⁷.
- **Its clamps,** in this order:
  1. against `w_i`: `d_i` lies between `−w_i` and 0, so `w_i + d_i` keeps the sign of `w_i` or is zero (at the
     admitted maximum density the factor is about 329, so this clamp binds);
  2. `|d_i| ≤ 2⁴⁰` v-units.
- **The result:** `Linear::Change(c + d)` or `Linear::Change(k + d)`. Each component is at most 2⁴¹, inside `i64` with no
  further check.
- **What "no reversal" means: on the body axes only** (review r5, finding 2; review r6, finding 1).
  - For the whole model step, `w_i + d_i` never has the opposite sign of `w_i`.
  - **Nothing is claimed in the parent frame.** The clamps act per body axis. Where one binds on some axes and not
    others (the clamp against `w_i`, or the 2⁴⁰ cap), it changes the impulse's direction before the integrator
    rotates it (row 7), and the parent-frame airflow can then reverse by far more than a rounding quantum.
  - **Why it is scoped, not enforced in the parent frame.** The seam gives the model a body-frame change, and the
    integrator owns the rotation (F4 §1). Enforcing the rule on the parent-frame velocity would make the model predict
    the integrator's rotation, coupling the two. The substitute is a seam test model. With an axis-aligned
    orientation the body-axis guarantee is the parent's.
  - The controller itself may reverse the airflow, when its target is the other way.
- **Tests,** each through the integrator:
  - **still-air hover:** identity orientation, `g = (0, 0, −9,810,000)` µm/s², Hurston's datum density, zero velocity
    and wind. The step is `Hold` on every one of 600 ticks, and the velocity is exactly zero;
  - **hover in moving air:** the same ship at rest in a carrier's frame, with a wind of 10 m/s along X. The first step is
    `Change(k + d)`, its vertical velocity changes only by the compensation's residual (no descent at gravity's rate),
    and its body X airflow moves toward zero without passing it;
  - **tilted compensation** (review r6, finding 3; review r7, findings 1–2): grid gravity `2³⁰ (1, −1, 1)` µm/s², the
    stored quaternion `(472644316, 472644316, 0, 840319110)`, a parent-frame wind of `(2, 0, 0)` v-units, and a
    density high enough for the damping clamp to bind:
    - **ample thrust:** `d = (1, 1, 1)`, and the integrated velocity change `R(k + d) + g`, through the integrator, is
      `(0, 2, −2)` v-units. Separately labelled, the standalone calculation `R k + g` is `(−1, 1, −3)`, within the
      projection bound;
    - **a tight box:** the same with the positive X limit set to 498,251,239, which passes the exact hold test and
      clips the request by one v-unit. The standalone residual is within the same bound;
    - **the cycle:** after the first tick, with zero density and gravity fixed. Counting the moving-air step as
      tick 1, the ample-thrust run's parent velocity is (−3, 3, −4) v-units on tick 5 and (−3, 3, −5) on tick 6;
      the test asserts that, and the alternation on every tick from 5 to 24 (review r8, finding 2);
  - **identity orientation:** zero wind and gravity, target zero, `u_air = +10` at high density. The tracker's
    `c = −5`, the impulse `d = −5` (clamped from about −1,645), the combined change `−10`, and the airflow ends at 0;
  - **45° yaw:** the same with parent velocity `(5, 0, 0)`. Its body velocity rounds to `(4, −4, 0)`, the combined
    change is `(−4, 4, 0)`, and after rotation the parent velocity is `(−1, 0, 0)`: the body axes are stopped, the
    parent axis is not, as stated;
  - **one axis capped** (review r6, finding 1): at 30° yaw, an airflow large enough on body X that its impulse reaches
    the 2⁴⁰ cap while body Y is damped exactly to zero. Body X keeps its sign and body Y ends at zero; the parent
    velocity is whatever the rotation gives, and is recorded;
  - a controller change that itself reverses the airflow: the damping opposes the new direction and stops at zero;
  - the maximum density with `u_air` at `±(2⁶³ − 1)` on each axis: no overflow, the impulse at its 2⁴⁰ cap;
  - zero density, which holds exactly as F4's substitute does;
  - both targets.

## 6. Determinism

Everything that enters state is an exact integer, or F4's quantised arithmetic, or one of the `f64` paths below. Each
`f64` result is quantised to an integer before it enters state.

**Integer throughout:** the gravity law and sources (§3), the spin phase (§2.1), crossings (§2.5), containment, the hold
test, the controller and the integrator, and every bisection step of the curve evaluator (§5.4, 256-bit integers).

**`f64` with `libm`, for the transcendental functions:** `exp`, `ln` (density), `atan2`, `cos` (aero), `sin`, `cos`
(spin).

**Why `libm` rather than integer approximations.** It is the contract F4's orientation and contact paths and F3's
terrain sampler already use, and the determinism script already checks it. An integer approximation of `exp` or `atan2`
would need its own error proof and would follow the client's laws less closely, without making the result more
deterministic.

**Why these paths give the same bits on Windows and Linux:**
- Their inputs are integers converted exactly (below 2⁵³), or rounded once by IEEE round-to-nearest-even (`n(t)` and
  `D`, and a ship mass above 2⁵³ g, §5.4), or raw `F32` bits widened exactly.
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
| Aero coefficients and curves (the curve bisection's interior comparisons excepted: exact integers, §5.4) | per tick in atmosphere | µm/s² per component (F5-8) |

**Witnesses** (`scripts/check_determinism.ps1`, both targets, a `uc-conformance` line each):
- spin quaternions at ticks 0, 1, a quarter, half and three quarters of a revolution, `P_ticks − 1`, `P_ticks` and 2⁴⁰;
- gravity vectors at the centre, on each axis, at `r₁` and one µm either side, at `R_out` and one µm either side, and at
  Lorville's pivot;
- density at the datum, at 1 km, 10 km, the top and one µm either side of it;
- aero accelerations at 13 airflow directions (each axis both ways, the diagonals, a near-zero speed and the cap), and
  each curve at its knots, its ends and between;
- the crossing corpus;
- the schema-2 field extraction (`uc_world_walk::atmosphere`, code review r6): the falloff from a synthetic pivot's
  override and from its class, the pressure, temperature and height, each as raw bits, `si` and the selected source, in
  the `world` line;
- a free fall's final state hash.

## 7. Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound / overflow |
|---|---|---|---|---|
| F5-1 | the radius: `ρ_s = ⌊√S⌋` in s-units from the exact `S = Σ sᵢ²` | stage 2, in a body frame | floor (`u128::isqrt`) | only after the exact s-unit tests (inside the body's sphere grid, ≤ 2⁴⁸ µm, per axis then squares, and within `R_out` by squares, for gravity; within `R_out` per axis then by squares for the atmosphere); `S < 3 · 2¹²⁰` |
| F5-2 | the radius in µm, `r̂ = ⌊(ρ_s + 1,800) ÷ 3,600⌋` (the exact radius rounded once); in the falloff clamped to `[r₁, R_out]` | stage 2 | half up, once | `r̂ ≤ 2⁴⁸` |
| F5-3 | the gravity magnitude `g₀ (R_out − r_c)² ÷ (R_out − r₁)²`, then each component `g · sᵢ ÷ ρ_s` in s-units | stage 2 | half away | below 2¹²⁶ and 2⁹⁰; `|g| ≤ |g₀|` by the clamp |
| F5-4 | a gravity vector rotated down a link (`rotate_t`) | stage 2, per link | half away (F4 row 6) | `|g| ≤ 2³¹` |
| F5-5 | a body's Ω in w-units | once per body | half away | `|Ω| ≤ 2⁴⁰` |
| F5-6 | the spin quaternion | once per body per tick | F4 row 8, twice (the spin, then its composition with `q_epoch`) | unit scale; within 2⁻²⁸ rad of the analytic `R_epoch R_z(−θ)` (§2.4) |
| F5-7 | airspeed → mm/s, then the 2²⁴ mm/s cap | stage 3, in atmosphere | half away; the cap truncates (F4 row 4) | |
| F5-8 | aerodynamic acceleration: lift and drag each converted by the mass and rounded to µm/s² on their own, the drag clamped against the lattice airflow, then summed exactly and saturated (§5.4's order, steps 6–10) | stage 3, in atmosphere | half away, per term | ≤ 2⁴⁰ per component |
| F5-9 | the U fields' `f32` bits (§5.2) → ppm | once per asset, at session creation in `uc-rules` | half away, from the exact `f32` value | admitted ranges of §5.3 |
| F5-10 | density → mg/m³ | stage 2 | half away, once | ≥ 0, ≤ 2⁴⁰ |
| F5-11 | curve evaluation: knot comparisons in binary64; inside the segment, an exact-sign bisection of at most 50 steps in 256-bit integers from the original ppm integers (never their binary64 conversions); then `B_y` in binary64 at the dyadic parameter | stage 3 | the decision none (exact); `B_y` binary64, inside F5-8 | admitted curves only (§5.3); numerator below 2¹⁷¹, every comparison below 2²⁵⁵ |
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
  star-frame position, carried by the rules through the chain at each tick (the hangar through the city and Hurston),
  is within the chain bound, in Euclidean norm, of an independent analytic composition: per spinning link
  `11 · 2⁻³¹ |d| + √3/2` (§2.4), per rotated static link `3 · 2⁻³¹ |d| + √3/2`, an earlier error grown by at most
  `1 + 3 · 2⁻³¹` per later link (code review r5).
- **Hover within the lattice.**
  - The Golem, C2 and Gladius level above Lorville (body +Z along the local radial; body source), on Hurston's axis,
    in the city frame and in both hangars (grid source) hold every tick for 36,000 ticks, with zero velocity and each
    axis's applied fraction equal to the hold's compensation of the sampled gravity, truncated. (Code review r2: at
    identity orientation in Hurston's frame, Lorville's latitude puts 7.38 m/s² on body −X, beyond the C2's and the
    Gladius's −X limits; there the hold is refused and the ship moves, which the test asserts. The Golem holds there.)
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
  - Every link F4 admitted is admitted; so is a body link at 2,000 km.
  - **F4's tests the rule changes** (review r5, finding 4). The new bound admits links F4 denied, so PR 1 updates, in the
    same PR as the rule:
    - `a_rotating_link_bounds_its_offset` (`crates/uc-rules/tests/flight.rs`): its body 1,300 km out in a frame turning at
      60,000,000 w-units (1 °/s) has a product of about 2.8 × 10²³, below 2⁹², so it now **leaves**. The test asserts
      that, and keeps a denial above the new threshold: the same offset at `ANGULAR_MAX` (2⁴⁰ w-units, product above
      2⁹²) is denied, and 1,200 km at that rate (below 2⁹²) leaves;
    - the `rotating` corpus case (`crates/uc-conformance/src/scripts.rs`): its third body moves beyond the new threshold
      for the case's own spin rate, so its reframe is still denied, and the case is re-baselined with the rule change
      (WP-N2).
  - **The full link, with legal operands either side of its threshold** (review r4, finding 6): `Ω = (0, 0, 2⁴⁰)` w-units
    (`‖Ω‖` at its bound) with an offset of `2⁵²` s-units on the X axis is admitted, and `2⁵² + 1` is refused;
    `Ω = (0, 0, 1)` with an axial offset of `position::MAX` and an identity orientation completes the full reframe
    (review r5, finding 5). Both targets.
  - **The widest offset is a predicate test only:** `position::MAX − position::MIN` on one axis passes the product
    predicate with `Ω = (0, 0, 1)`, but the full carry is **expected to be denied**, because the transformed position
    leaves the admitted range (`World::carry` checks it after every link, spinning or not).
  - A body-link round trip's velocity error is within the stated bound.
- **Combined boundary bound** (§2.4; review r1, finding 5; review r3, finding 1).
  - For an admitted spinning radius, `2⁶⁴ < D_b < 2⁶⁵`, so no integer rate makes `max |Ωᵢ| · D_b` exactly 2⁹². The
    test uses adjacent realisable bodies instead. For a synthetic radius, `P*` is the shortest period in whole
    milliseconds whose rounded rate (row F5-5) passes, so its rate is at most `⌊2⁹² ÷ D_b⌋`. The body with `P*` is
    admitted, and an exit at the band's edge plus one tick's largest displacement commits; the body with `P* − 1` ms is
    refused.
  - **The product predicate alone** (a helper-only unit test; its operands need not be legal positions or rates):
    `(2⁴⁰, 2⁵²)` and `(1, 2⁹²)` admitted, `(1, 2⁹² + 1)` and `(2⁴⁰, 2⁵² + 1)` refused.
  - **The exit test's exact comparison:** at `b` and `b + 1` s-units, on an axis and off it; at `(2⁶⁴, 0, 0)`; and,
    end to end through a restored entity, at `(position::MAX, position::MAX, position::MAX)` (the per-axis step, no
    squaring). Wider inputs appear only in helper-only tests.
  - **Beyond `D_b`, both outcomes** (review r4, finding 2):
    - a successful exit beyond `D_b`: a synthetic body turning at `‖Ω‖` = 1 w-unit about `+Z`, with an entity on the
      spin axis at `D_b + 1` s-units; the link check passes, the cross velocity is zero, and the exit commits;
    - a failed one: an entity beyond the link limit stays in the body frame with its parent's gravity source, and
      retries each tick.
  - Overlapping sibling exit bands are refused.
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
  - **Refusal paths** (review r2, finding 2), each with the entity's frame, membership epoch and crossing count checked:
    - an entity restored in the moon's frame beyond the moon's link limit: no step committed, retried each tick;
    - a two-level exit whose second step would leave the admitted range: the first step committed, the entity left in
      the planet's frame outside its grid, the second retried on later ticks;
    - an entity restored in the planet's frame beyond its link limit: no step committed;
    - an entity whose walk is `OutOfRange`: no step tried, the vacuum sampled;
    - (review r3, finding 3) **a depth-limited carrier**: a C2 whose frame carries a chain of ships at the depth limit
      reaches Hurston's sphere with valid motion; its entry is denied by the depth limit, it stays in the star frame
      inside the sphere (no body gravity), and it enters on the first tick after the chain shrinks;
    - **an exhausted epoch**: an entity whose membership epoch is `u64::MAX` (restored) is refused entry, and so is a
      ship whose own frame's epoch is `u64::MAX`;
    - **only the angular rate** (review r4, finding 3): a ship in Hurston's star-frame neighbourhood whose body rate is
      within one w-unit of `ANGULAR_MAX` on the axis the body's `Q⁻¹ R⁻¹ Ω` term adds to. Its entry passes the
      position, velocity, link, depth and epoch checks, and fails only the final rate. Neither the membership epoch nor
      its own frame's epoch changes, and it retries each tick;
    - **a skipped entity**: an `OutOfRange` walk skips stage 6, keeps its frame, and is outside the guarantee;
    - **more than 16 crossings in one tick** (review r4, finding 4): two sibling branches of nine nested synthetic bodies
      under one star. An entity in the innermost body of one branch whose end position lies outside all nine and inside
      all nine of the other branch makes 9 exits and 9 entries in one tick, 18 crossings, and ends in the other branch's
      innermost frame;
    - **a command reframe, then a refused exit**: on a slowly turning synthetic body, a stage-1 command reframe places
      an entity beyond `D_b` but within the link check; it then moves outward, and its automatic exit fails the link
      check: the exit is not committed, retried each tick.
  - A reframe that would leave the range is not committed. Checkpoint and replay in the band, across each crossing,
    across the chord tick and across each refused step; swapped ids give the same result.
- **World schema 2.** `uc-pack` round trip and refusals (each new model with two raw values, a wrong model, an `si` out
  of range). The archive test reproduces Hurston's three new fields and the Sourced notes. The parser fixtures pass
  on both targets, and schema 1 still decodes. The production field selection and conversion (`uc-world-walk`, which the Linux
  gate builds) runs in the cross-target witness; the archive reading stays in `scviewer-core` (code review r6). A
  bundle built in memory meets the codec's section rules at admission (`Bundle::check_sections`, code review r6–r8):
  ids, known schemas, one section per `(kind, id)`, one world, and each kind's payload rules.
- **Admission.** A body grid above 2⁴⁸ µm (spinning or not), a body grid that is a box or `WholeFrame`, overlapping
  sibling body grids, an out-of-range period and an authored grid gravity component of 2³⁰ + 1 µm/s² are each refused
  at session creation; a grid component of exactly 2³⁰ is admitted, and its vector rotated down 16 links fits `i64`.
  (Code review r5: sourced on the system frame and sampled by a body entity in a depth-16 frame, fifteen links down,
  bit-identical to a per-link oracle; the sixteen-link arithmetic bound on its own, every sign pattern through varied
  chains.)
  **A zero-period body** (review r3, finding 2) is admitted as a static body: its frame's orientation is `q_epoch` at
  every tick, it has no `Ω` (its link has no cross term and no `D_b` condition), and its crossings, gravity and
  atmosphere behave as a spinning body's at `θ = 0`. A moon whose grid with its exit band reaches one µm beyond its planet's grid
  (`|c| + r + h = r_P + 1`) is refused; at `r_P` exactly it is admitted.
- **Atmosphere outside the sphere** (§4.2 step 1; review r2, finding 1): the far-out cases of §4.2 on both targets,
  as a witness line.
- **Publication.** `UcFrame.orientation` of Hurston at two ticks differs as `q(t)`; a body without spin publishes its
  static words; a zero-period body with a nonidentity `q_epoch` publishes exactly its stored words at creation
  and after each step (code review r7); `UC_CAP_ENVIRONMENT` is set. The game builds, and its corpus run equals `uc-bot`.
- **Seam.** The hover and crossing cases run with the substitute model.
- **Corpus.**
  - New flight-dependent cases per model: `hover-body`, `hover-grid`, `body-spin` and `grid-crossing`. `body-spin`
    flies a ship across its command reframes (code review r5), so its goldens differ between the models from the
    reframe on.
  - The model-independent `crossing`, on a synthetic world fixture (a body with a grid, a city, a hangar) committed in
    `uc-pack`'s fixtures.
  - `scripts/check_determinism.ps1` equal on both targets.
  - **The case reader's contract** (code review r6, r10, r11, r12): `uc-conformance/corpus/case-parsing.json` lists case
    texts (missing, null, repeated, unknown and miscased keys; wrong JSON types; number spellings and ranges; id texts;
    the payload's length; the restore boundary; the log's order; positional
    arrays for objects; JSON's own syntax: literal case, quotes, NaN and Infinity, number spellings, trailing commas,
    comments, control characters and lone surrogates in strings) with the Rust runner's verdict (serde, then the
    replay); the game's reader (`UnrealCitizen.Sim.CaseParsing`) reaches the same verdict on each.
- **Regression.** F4's data-match rows (R1–R7, synthetic in CI and real at prep), creep and contact pass unchanged:
  their environments are zero. Every other F4 test and corpus case passes unchanged, except the two the link rule
  changes (above).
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
    rational arithmetic where they allow and in 256-bit floating point for `exp`, with no lattice and no F5-8
    quantisation: an unquantised trajectory, so the comparison measures the accumulated lattice error (review r7,
    finding 5). The per-step witnesses check F5-8 itself.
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
  - **the half-mm/s boundary, after integration** (review r5, finding 3): a light synthetic ship with zero lift, thrust
    and gravity, identity orientation, at airspeeds of 29,999, 30,000 and 30,001 v-units along X. The first rounds to
    0 mm/s and gets no drag; the other two round to 1 mm/s (60,000 v-units), their drag change is clamped to the
    lattice airflow (−30,000 and −30,001), and each ends at exactly 0, never at −29,999;
  - **the evaluation order** (review r6, finding 2): a synthetic case whose drag and lift on one body axis are −0.6 and
    +1.2 v-units before rounding gives 0, not +1;
  - **a rotated clamp** (review r6, finding 1): §5.4's 30° yaw case, through the integrator. The body-axis guarantee
    holds, and the parent velocity is about (−10,000, 17,321, 0) v-units, as stated;
  - near-zero dynamic pressure (1 mm/s at the top's density) gives a finite force that rounds to zero;
  - the admitted extremes (every coefficient 10⁴, curves at ±10, density at its bound, the airspeed cap) stay finite
    and saturate at ±2⁴⁰ µm/s²; a drag curve dipping below zero gives zero drag, not thrust;
  - **oversized drag before the clamp** (review r7, finding 3): an admitted 1 g ship at 100 m/s forward in 1 kg/m³
    air, with the base lift and both multipliers at 10⁴ and `liftInducedDragReductionFactor` at its **minimum** (10⁻⁶).
    The forward drag term is about 5 × 10⁴⁴ µm/s², converts saturating to `i128`, is clamped to −6 × 10⁹ v-units
    (the lattice airflow), and stops the body X airflow at exactly 0, with no overflow on either target;
  - **binary64 rounding in the oracle** (review r9, finding 1): §5.4's 5 g witness gives −4 v-units in F5-8 and in
    the oracle;
  - **an exact zero strictly between knots** (review r12, finding 1): the segment with controls (0, −1), (1, −1),
    (0, 1), (1, 1), at exactly x = 0.5, with the interior-knot witness's unit pressure, mass, pitch-lift coefficient
    and multiplier. The first midpoint gives `d = 0.0`, the evaluator returns y = 0, and the lift is **0 v-units** on
    both targets; continuing the bisection past the equality would have given −7;
  - **an interior knot** (review r11, finding 1): a three-knot curve whose first segment has the controls (0, 0),
    (0.5, 1), (0.5, 1), (0.5, 0) and whose last knot is at x = 1, evaluated at exactly x = 0.5, with `q` = 1 Pa, a
    1 kg ship, unit pitch-lift coefficient and multiplier, and every other force zero. The evaluator returns the
    knot's y = 0, so the lift is **0 v-units**; bisection inside the segment would have given t ≈ 0.999996181,
    y ≈ 0.000011457 and +11;
  - **the mass conversion** (review r11, finding 2): a ship of 2⁵³ + 1 g, whose `grams as f64` is 2⁵³, gives the
    same result in F5-8 and in the oracle;
  - **the unit conversion's rounding** (review r10, finding 1): a 1 kg ship moving forward at 9 mm/s in 1 kg/m³ air,
    with unit base drag and drag multiplier and zero lift and curve drag. `9.0 ÷ 1,000.0` gives a drag acceleration
    of 40.499999999999993 µm/s² (multiplying by 0.001 would give 40.500000000000007). The lattice airflow is
    540,000 v-units, so the clamp keeps it, and the result is **−40 v-units**, in F5-8 and in the oracle;
  - **the largest lift** (review r9, finding 2): §5.4's 1,000 atm, 1 K extreme gives 1.04322 × 10³² µm/s², below
    2¹⁰⁷, converted without saturation and summed exactly; its datum density is asserted as 352,977,447,066 mg/m³
    (F5-10; review r10, finding 2);
  - **opposing lift and drag** (review r8, finding 1): an admitted 1 kg ship moving up at 100 km/s in 1 kg/m³ air,
    with `C_L` = 1 and unit lift and drag multipliers and induced-drag factor. The force uses the capped airspeed and
    gives about +1.41 × 10¹⁴ v-units of lift; the signed drag clamp, on the lattice airflow, gives −6 × 10¹². Their
    exact sum saturates to **+2⁴⁰**, never −2⁴⁰;
- **Curve and coefficient admission** (§5.3; review r1, finding 7). Each refused at `Content::new` with the ship's
  name and the curve's path: no points; 7 points; 66 points; a knot repeated in x; knots reversed; a segment with
  `b² = a c + 1` (and `b² = a c` admitted); `a = −1`; an x or y one ppm out of its domain; a coefficient one ppm above
  10¹⁰; a zero `liftInducedDragReductionFactor`. A single-triple curve evaluates as a constant.
- **The exact bisection** (§5.4; review r13, finding 1), each required, on both targets:
  - **a root at a non-dyadic parameter:** the segment (7/16, −1), (5/8, 0), (1/4, 1), (1, 2) at exactly x = 0.5,
    with the interior-knot witness's unit pressure, mass, pitch-lift coefficient and multiplier. The root is at
    t = 1/3; the evaluator returns t = 0.3333333333333335 after 50 steps, `y` ≈ 4.4 × 10⁻¹⁶, and the lift is
    **0 v-units** (a floating tolerance gave +31);
  - **the Golem's first `yawLift` segment** (crossed handles; controls at x = 0, 0.195, 0.133, 0.221 as ppm) at
    exactly x = 0.1875: the returned parameter is within 2⁻⁵¹ of an exact rational oracle's root, inside the 2⁻⁵⁰
    tolerance (the floating tolerance missed it by 2.12 × 10⁻¹⁵);
  - **an exact dyadic zero:** the round-12 segment, zero on the first step;
  - **exact comparisons from the ppm integers, not their binary64 conversions** (review r14, finding 1): x controls
    (490000, 520000, 460000, 580000) ppm, y controls (−1, 0, 1, 2), query 0.5, with the unit-force fixture. The exact
    ppm curve has its root at t = 1/3, and the result must be **0 v-units**. Converting the x controls to binary64
    first and then comparing exactly finds t ≈ 0.33333021035 and gives −9 v-units; this test tells the two
    interpretations apart;
  - **a deep dyadic root** (review r14, finding 2): the linear segment with x controls (0, ¼, ½, ¾) at the query
    `3 · 2⁻⁵⁴`: the exact root is `t = 2⁻⁵²`, and the returned parameter is `2⁻⁵¹`, within the 2⁻⁵¹ bound;
  - **the integer ranges:** a segment with every control at ±2 × 10⁶ ppm, with `x` at 1, at the smallest
    subnormal, and at 0, exercising each of the three cases for `c`; the 256-bit computation never overflows.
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
| Body admission | every body grid a sphere ≤ 2⁴⁸ µm (box, `WholeFrame` and larger spheres refused); authored grid gravity ≤ 2³⁰ µm/s² per component; `max |Ωᵢ| · D_b ≤ 2⁹²` (`D_b = 3,600 (r + h) + ⌈ε⌉ + 2⁶⁴`, `⌈ε⌉` the exact ceiling of `3 · 2⁻³¹ · 3,600 (r + h) + √3/2`); sibling body grids disjoint by `2h`; a nested body grid inside its parent's (`|c| + r + h ≤ r_P`); `|g₀| ≤ 2³⁰` µm/s²; checked `R + decay`, `R + height`; `R_out ≤ 2⁴⁸` µm and within the body grid; atmosphere height > 0 | **Declared** |
| Grid crossings | stage 6, by end position; entry inside the closed sphere, exit beyond `r + 1 m`; repeated to a fixed point (at most 16 exits, then at most 16 entries), stopping at the first refused step; bodies only | **Declared** |
| Endpoint sampling | a chord through a grid within one tick is not a crossing (no membership change, no reframe, no gravity inside) | **Declared** policy; amends WP-F0's F5 acceptance |
| Gravity: grid rule | a grid's own nonzero, non-inheriting gravity overrides; otherwise the parent's, rotated in; never added | **Sourced** (`class_148c51ff8__vf121`, `class_148c4d120__vf3`); amends WP-F3 §5.3 rows 4–5 |
| Gravity: the body grid's rows | the body law inside the grid within `R_out`; beyond it, the parent's; zero past the root | **Declared** |
| Body gravity law | full `fGravity` to `r₁ = min(R + decay altitude, R + 1,000 AtmoHeight)`, then `((R_out − r) ÷ (R_out − r₁))²` to zero at `R_out`; falloff on | **Sourced**: `sub_142713e00`, `sub_14667f2f0`, `sub_14665de20`, `class_148c4ab80__vf5`; falloff default `sub_1426ec3f0` |
| Body gravity: the near-centre test | omitted | **Declared** (separate row; see §12) |
| Body gravity and decay units | m/s² and m | **Sourced** (the law; previously declared, WP-F3) |
| Atmosphere membership | the nearest body ancestor's, through grids and interiors; no body ancestor is vacuum; outside `R_out` (per axis first) vacuum | **Declared** |
| Altitude | `max(0, |p − C| − R − offset)`, offset 0 | formula **Sourced** (`sub_142674580`); offset **Declared** 0 |
| Pressure profile | `p₀ · exp(−h ÷ H)`, `H = top ÷ ln(p₀ ÷ 10⁻⁴)`; admitted only with `t = 0` | terms **Sourced** (`sub_142674580`, `class_1483bd990__vf4_off72`, `class_1483bd990__vf254`); the incoming value `= p₀` and the `t = 0` restriction **Declared** |
| `PressureLinearFalloffInterpolation` | the pivot's override, else its class's (0.0 for Hurston) | value **Sourced** (DataCore); that the client reads this field **Declared** (inferred from its offset) |
| Atmosphere boundary and admission | `in_atmosphere` to `top`, vacuum above; airless when the pressure raw is 0; `Atmospheres` on `F32`, `10⁻⁴ < p₀ ≤ 1,000` atm, `1 ≤ T_base ≤ 10,000` K; density ≤ 352,977,447,066 mg/m³ (reached at 1,000 atm, 1 K) | **Declared** |
| Pressure unit | atmospheres | **Sourced** (`sub_143e71390`; previously declared, WP-F3) |
| Density | `ρ = p · 101,325 ÷ (287.058 · T_base)`; composition and humidity unused | **Sourced** (`sub_143e71390`) |
| Speed of sound | `√(1.4 · 287.058 · T_base)` m/s; not used by F5 | **Sourced** (`sub_1447e7630`) |
| Client constants | 10⁻⁴ atm at the top; 101,325 Pa/atm; 287.058 J/(kg·K); γ 1.4 | client constants, cited (`sub_142674580`, `sub_143e71390`, `sub_1447e7630`) |
| Air velocity | at rest in the body frame (no wind map); carried down to the entity's parent frame from the stage-1 snapshot; no shielding by carriers | **Declared** |
| World schema 2 | `atmosphere_height` (km), `base_temperature` (K), `pressure_linear_falloff` (fraction, with its source) | **Sourced** fields (the last one's reading declared) |
| Aerodynamics law | `q`, `α`, `β`, `C_L`, lift, drag with induced, pitch and yaw terms, from `AerodynamicsParams` | **Sourced** (`sub_1447ebed0`, `sub_1447fc6a0`, `sub_1447e7630`, `sub_1447b2cf0`) |
| Aerodynamics: whole ship, not surfaces | the reference model reads the controller's law; F2's aero surfaces are carried and unused | **Sourced** law; the scope change amends WP-F0 and WP-F2 (§13) |
| Aero declared parts | lift along local +Z; the Bézier evaluator and curve admission; the induced-drag guard by cancellation; drag bracket ≥ 0; gear retracted; root mass; `stallSpeedModifier` unused; coefficient bounds | **Declared** (each in §12) |
| Aero structure | linear only, no torque; compensated in the thrust box; zero in vacuum; 2²⁴ mm/s input cap; drag never reverses the airflow per body axis before rotation (no parent-frame bound); one evaluation order with saturating conversion | **Declared** (no torque agrees with the client's function) |
| Flight schema 2 | every leaf of `IFCSParams`, `AeroSurface`, `SCItemThrusterParams` and `CapacitorAssignmentInputOutputDef`, classified in Appendix A (checked both ways by the archive test); new fields as raw `f32` bits, triples in record order; types of §5.2 | storage units (WP-F2's rules); layouts **Sourced** (`sub_1447ff5c0`, `sub_1447fc6a0`, `sub_1447fc2b0`, `sub_1447f8030`, `sub_1447fcd20`, `sub_1447fe990`, `sub_144800730`, `sub_1447fd840`); **owner decision** 2026-12-01 |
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
| Body admission bounds, crossing margin 1 m | 2.4, 2.5 | a body beyond them | refused at session creation; `D_b` takes the exact ceiling of the one-way error `ε`, so a body is refused only when its product truly exceeds 2⁹²; beyond `D_b` an exit is decided by the link's exact check alone, and one it refuses stays in the body frame |
| Crossings by end position (endpoint sampling) | 2.5 | a chord through a grid within one tick | no crossing committed: a path rule would commit two, with two epoch increments, two reframe roundings (up to about 2.8 mm and 0.18 mm/s each at Hurston's edge) and gravity for the part inside; on the route nothing, since gravity is zero there |
| Refused crossing steps | 2.5 | any `reframe` denial (the admitted range, the link check, the final angular rate, the depth limit, an exhausted epoch), or an `OutOfRange` walk, which skips stage 6 | the entity keeps its last committed frame and is retried each tick; outside the membership guarantee meanwhile |
| Nested body grids inside their parent's | 2.4 | a moon whose grid and exit band reach beyond its planet's grid | refused at session creation |
| Body grid rows 1–2, zero past the root | 3.1 | a body whose parent frame has gravity | beyond `R_out`, the parent's gravity, not the planet's zero; on the route the parent has none |
| Near-centre test omitted | 3.2 | a point within about `√R_out` m of a body's centre (1,039 m for Hurston, 999 km under the terrain) | the client may differ there; nothing flies there |
| Atmosphere height 0 refused | 4.2 | a body with no atmosphere height | refused until a route needs one (the client's law would end its gravity at the surface) |
| Atmosphere membership through interiors; stations vacuum | 4.1 | an entity in a hangar or station | hangar under a body: that body's air; station interiors: vacuum for flight |
| Altitude offset 0 | 4.2 | a body whose client flag applies its ±12 km offset | its atmosphere would sit up to 12 km off; the field was not found in data |
| Incoming pressure `= p₀`; `t = 0` only | 4.2 | the incoming value is something else; a body with nonzero `t` | every density would scale by that value's ratio to `p₀`; a body with nonzero `t` is refused |
| Inferred `PressureLinearFalloffInterpolation` mapping | 4.3 | the client reads another field | `t` might not be the client's; only `t = 0` is admitted, so a mismatch shows as a refusal or as no difference |
| Boundary at the top; admission ranges | 4.2 | flight above the top | vacuum, where the client keeps 10⁻⁴ atm and below (109 mg/m³ at Hurston's top) |
| No wind map; no shielding by carriers | 4.4 | wind in the client; a ship parked in a moving carrier's hold in air | no wind; that ship feels the airflow past the carrier |
| Air carry refused or unrepresentable → atmospheric vacuum, gravity kept | 4.4 | a carrier beyond the link check, or a wind beyond `i64` | the entity sees no air that tick, but is still held by gravity |
| The substitute's damping | 5.5 | the substitute model only | a declared seam-test rule: clamped, never reversing on the body axes, never hidden by a hold, and a hold in still air kept |
| Non-reversal on body axes only | 5.4, 5.5 | a non-axis-aligned orientation where a clamp or cap binds on some body axes and not others | the parent-frame airflow can reverse, and no bound is claimed (30° yaw example: about −10,000 v-units on parent X) |
| One aerodynamic evaluation order | 5.4 | always | lift and drag rounded separately before summing; a sum rounded once would differ by up to a quantum |
| Moving-air hold residual and cycle | 5.5 | the substitute holding in moving air, tilted | a standalone residual of at most `(1 + ε)(ε ‖g‖₂ + √3/2) + ε ‖g‖₂ + √3/2` v-units (`ε = 3 · 2⁻³¹`); the integrated change within one v-unit per component of the separately rounded parts; afterwards the tracker may cycle outside the deadband (the tilted case: (−3, 3, −4) from tick 5 and (−3, 3, −5) from tick 6) instead of holding |
| Whole-ship aerodynamics, surfaces unused | 5.1 | always (a scope change from F0's row and F2's surface contract) | the reference model's force comes from the controller's law; F0 and F2 amended (§13) |
| Lift along local +Z | 5.3 | the client's constant axis is another | lift points the wrong way in the ship frame (the client's axis is "most likely" +Z) |
| Bézier evaluator and curve admission | 5.3 | a value between knots; a curve that fails admission | values between knots may differ from the client's; a failing curve refuses the ship |
| Induced-drag guard by cancellation | 5.3 | airspeed so low that the client's `ε` binds | the client's induced drag is smaller there; both are near zero |
| Drag bracket clamped at 0 | 5.3 | a drag curve below zero between knots | no drag instead of a small thrust |
| Gear retracted | 5.3 | a ship with its gear down in air | no gear drag (the Golem's 300 × q × 5 would be large); F7 adds gear state |
| Root part mass | 5.3 | always | accelerations use the root mass, not the loaded physics mass (as F2 §3's provisional rows) |
| New fields as raw `f32` bits, triples in record order | 5.2 | a later model reading them | it chooses its units and axis mapping then; nothing is pre-quantised or mapped now |
| Carried, unused (`stallSpeedModifier` and every unused field of §5.2) | 5.2, 5.3 | a ship whose unused fields would change the client's motion (`stallSpeedModifier` ≠ 1: none on the route) | that behaviour is missing from the reference model; a later model adds it without a format change |
| Coefficient and curve bounds | 5.3 | a record beyond them | the ship is refused at session creation |
| No torque; drag non-reversal; 2²⁴ mm/s input cap | 5.4 | always; very light ships at high speed; airspeeds above 16.8 km/s | angular control stays the records' envelope; drag cannot overshoot; force of the cap above it |
| `libm` determinism; rounding rows | 6, 7 | always | identical on both targets; results differ from the client's `f32` in the last digits |

## 13. Contracts this package amends, per PR

Each PR updates the documents whose contract it changes (review r1, finding 10).

| PR | Document | Change |
|---|---|---|
| 1 | `WP-F3-world-pack.md` §5.3 and its register row "Gravity outside grids" | rows 1–2 gain "within `R_out`"; rows 4–5 follow the client's grid rule; a zero non-inheriting grid no longer gives Zero; provenance Sourced with the citations; a note under "Amendments" |
| 1 | `uc-pack`'s `Section` (F2's format) | carries its decoded `schema`; requirements are checked against it, never against `Kind::schema()` (§4.3) |
| 1 | `WP-F3-world-pack.md` §2 (`Interpreted` models), `docs/pu/simulation-pack.md` | world schema 2: the three fields, the `Kilometres` and `Kelvin` models; the unit rows for gravity, decay and pressure become Sourced |
| 1 | `WP-F4-flight-rules.md` §2 "Numerics of a link" and its register row | the max-norm product bound replaces `‖d‖ ≤ 2⁵²`; body links as a rotating link |
| 1 | `crates/uc-rules/tests/flight.rs` (`a_rotating_link_bounds_its_offset`) and the `rotating` corpus case | updated to the new bound, each keeping a denial above it; the corpus re-baselined (§8) |
| 1 | `WP-F0-phase1-plan.md` row F5, exit check | "each frame crossing committed once in the corpus" gains: "crossings are decided by each tick's end position; a chord through a grid within one tick is not a crossing (WP-F5 §2.5, declared)" |
| 1 | `docs/04-persistent-universe.md` §4 | PR 1's rows of §9 |
| 2 | `WP-F0-phase1-plan.md` row F5 and "Flight-model seam" ("Aerodynamics belong to the model") | the reference model's lift and drag come from the flight controller's `AerodynamicsParams` (the client's whole-ship law, flight schema 2), not from its aero surfaces |
| 2 | `WP-F2-flight-data.md` §2 ("the F5 contract") and §1's kinds | the aero surfaces stay carried and are not F5's input; flight schema 2 is added with every flight-model field (§5.2), its carried-unused list and its archive test |
| 2 | `WP-F0-phase1-plan.md` "Later: our own atmospheric flight model" | the owner's 2026-12-01 direction (§10), and that its data is already in flight schema 2 |
| 2 | `docs/pu/simulation-pack.md` | flight schema 2 |
| 2 | the reference-model corpus witnesses | re-baselined for the `REF` version 2 tag: tag-only changes compared against the reviewed PR 1 run, unchanged vacuum fixtures also against F4, cases whose motion changes in air given their own expected results (§5.2) |
| 2 | `docs/04-persistent-universe.md` §4 | PR 2's rows of §9 |

## Appendix A — the flight schema 2 inventory

Every leaf of the four record types, by path. Classes and types are those of §5.2; "NN" is `NonNeg`; units are as
authored and, unless marked, inferred from the field's name and its use. The archive test compares this list with
the record schema both ways.

### `IFCSParams` (the flight controller; layout `StarCitizen.exe 4.10.201.48085 sub_1447ff5c0` and the members cited below)

| Path | Class | Type | Unit |
|---|---|---|---|
| `scmSpeed`, `boostSpeedForward`, `boostSpeedBackward`, `maxSpeed` | S1 | — | m/s |
| `maxAngularVelocity` | S1 | — | deg/s |
| `speedProfile.angularVelocity` | S1 | — | deg/s |
| `authoredMotionLimits.linearMaxAcceleration`, `authoredMotionLimits.rotationMaxAcceleration` (`sub_1447f8030`) | S1 | — | m/s², deg/s² |
| `afterburner.` and `afterburnerNew.`: `afterburnAccelMultiplierPositive`, `afterburnAccelMultiplierNegative`, `afterburnAngAccelMultiplier`, `afterburnAngVelocityMultiplier`, `afterburnLinSpeedMultiplierPositive`, `afterburnLinSpeedMultiplierNegative`, `afterburnLinTimeToFullAccelerationMultiplier`, `afterburnAngTimeToFullAccelerationMultiplier` (`sub_1447fcd20`) | S1 | — | multipliers |
| `afterburner.` and `afterburnerNew.`: `afterburnerAngCapacitorScaling` | C | `Flag` | — |
| `afterburner.` and `afterburnerNew.`: `afterburnerAngCapacitorScalingCurve`, `afterburnerRampMapping` | C | `Curve` | x, y as authored |
| `afterburner.` and `afterburnerNew.`: `afterburnerCapacitorThresholdRatio`, `capacitorAfterburnerAngularCost`, `capacitorAfterburnerIdleCost`, `capacitorAfterburnerLinearCost`, `capacitorMax`, `capacitorRegenPerSec` | C | `Scalar(NN)` | capacitor units (and per second) |
| `afterburner.` and `afterburnerNew.`: `afterburnerPreDelayTime`, `afterburnerRampDownTime`, `afterburnerRampUpTime`, `capacitorRegenDelayAfterUse` | C | `Scalar(NN)` | s |
| `afterburner.` and `afterburnerNew.`: `capacitorAssignmentInputOutputRegen`, `capacitorAssignmentInputOutputRegenNavMode`, `capacitorAssignmentInputOutputUsage` | C | `Ref(CapacitorAssignmentInputOutputDef)` | — |
| `accelerationData.angularAccelerationLimiter`, `accelerationData.linearAccelerationLimiterDefault` | C | `Enum` | — |
| `accelerationData.angularThrustPowerAssignmentModifier`, `accelerationData.linearThrustPowerAssignmentModifier` | C | `Curve` | as authored |
| `accelerationData.positiveLinearScale`, `.negativeLinearScale`, `.positiveAngularScale`, `.negativeAngularScale` (`sub_1447fe990`) | C | `Triple(NN)` | multipliers |
| `positiveLinearScale`, `negativeLinearScale`, `positiveAngularScale`, `negativeAngularScale` (top level, `sub_1447fe990`) | C | `Triple(NN)` | multipliers |
| `linearLimiterType`, `pitchYawLimiterType` | C | `Enum` | — |
| `linearAccelDecay`, `angularAccelDecay` | C | `Scalar(NN)` | per second (inferred) |
| `jerkProfile.angAccelerationDecay`, `jerkProfile.linAccelerationDecay` (`sub_1447f8030`) | C | `Scalar(NN)` | per second (inferred) |
| `jerkProfile.angJerkTime`, `jerkProfile.linJerkTime` | C | `Triple(NN)` | s |
| `liftMultiplier`, `dragMultiplier` | S1 | — | multipliers |
| `scmMaxDragMultiplier`, `precisionLandingMultiplier`, `torqueImbalanceMultiplier` | C | `Scalar(NN)` | multipliers |
| `maxSpeedPrecisionModeFullProximityAssist`, `maxSpeedPrecisionModeZeroProximityAssist` | C | `Scalar(NN)` | m/s |
| `precisionMinDistance`, `precisionMaxDistance` | C | `Scalar(NN)` | m |
| `precisionAccelCurve` | C | `Curve` | as authored |
| `torqueDistanceThreshold` | C | `Scalar(Signed)` | m (−1 on the Golem: a sentinel, meaning not established) |
| `thrusterTypesForAngularControl` | C | `List(Flag)` | — |
| `refreshCachesOnLandingMode` | C | `Flag` | — |
| `atmosphericFlightParams` | — | a container: its members are the rows below | — |
| `atmosphericFlightParams.aerodynamicFXParams.aoaVapourTrailFXMaxGs`, `.aoaVapourTrailFXStrength`, `.machConeFXFalloff`, `.machConeFXStart` | X | — | visual effects (F9) |
| `atmosphericFlightParams.aerodynamicsParams.baseDragCoefficient`, `.baseLiftCoefficient`, `.controlSurfaceMinLinSpeed` (`sub_1447fc6a0`) | S1 | — | coefficients; m/s |
| `…aerodynamicsParams.maxPitchLiftCoefficient`, `.maxYawLiftCoefficient`, `.maxPitchDragCoefficient`, `.maxYawDragCoefficient`, `.landingGearDragCoefficient` | U | `Scalar(NN)` | m² (coefficients that include the area, §5.3) |
| `…aerodynamicsParams.liftInducedDragReductionFactor` | U | `Scalar(NN)` | m, inferred from §5.3's law: `L² ÷ (k² q)` is a force with `L` a force and `q` a pressure, so `k²` is an area (review r3, finding 9) |
| `…aerodynamicsParams.pitchLiftCoefficient`, `.invertedPitchLiftCoefficient`, `.yawLiftCoefficient`, `.pitchDragCoefficient`, `.yawDragCoefficient` | U | `Curve` | x: normalised angle (§5.3); y: fraction of the max coefficient |
| `…aerodynamicsParams.stallSpeedModifier`, `.maxInducedRollCoefficient` | C | `Scalar(NN)` | multiplier; coefficient |
| `…aerodynamicsParams.thrusterControlSurfaceMixRatioLerpTime` | C | `Scalar(NN)` | s |
| `…aerodynamicsParams.angularThrustModifier`, `.linearThrustModifier`, `.stabilityTorqueDerivative`, `.dampingTorqueDerivative`, `.maxControlTorqueCoefficient` | C | `Triple(NN)` | as authored |
| `…aerodynamicsParams.torqueCoefficient`, `.yawInducedRollCoefficient` | C | `Curve` | as authored |
| `…aerodynamicsParams.turbulence.groundTurbulenceEnabled`, `.windTurbulenceEnabled` | C | `Flag` | — |
| `…aerodynamicsParams.turbulence.groundTurbulenceAltitudeMax`, `.groundTurbulenceAltitudeMin` | C | `Scalar(NN)` | m |
| `…aerodynamicsParams.turbulence.groundTurbulenceSpeedMax`, `.groundTurbulenceSpeedMin`, `.windTurbulenceSpeedMax`, `.windTurbulenceSpeedMin` | C | `Scalar(NN)` | m/s |
| `…aerodynamicsParams.turbulence.groundTurbulenceAmplitude`, `.windTurbulenceAmplitude`, `.windTurbulenceCloudDensityModifier` | C | `Scalar(NN)` | as authored |
| `…aerodynamicsParams.surfaceAnimations.pitchAddRollVariable`, `.pitchAddYawVariable`, `.pitchMinusRollVariable`, `.pitchMinusYawVariable`, `.pitchVariable`, `.rollVariable`, `.yawVariable` | X | — | animation variable names (presentation) |
| `atmosphericFlightParams.commandControlParams.angularTrimLimits` (`sub_1447f8030`) | C | `Pair(NN)` | deg |
| `…commandControlParams.angularTrimLimitsTransitionBuffer` | C | `Scalar(NN)` | deg |
| `…commandControlParams.gLimiterCurvePower` | C | `Scalar(NN)` | exponent |
| `…commandControlParams.maxAngularVelocityGoal` | C | `Triple(NN)` | deg/s |
| `aeroSurfaces` | — | `List(AeroSurface)`, below | — |
| `damageHandling.thrustThresholdAngNeg`, `.thrustThresholdAngPos`, `.thrustThresholdLinNeg`, `.thrustThresholdLinPos` | C | `Triple(NN)` | as authored |
| `formationModeParams.handoverTimeAngularControl`, `.handoverTimeLinearControl` | C | `Scalar(NN)` | s |
| `formationModeParams.formationHudMessages` | X | — | localisation keys (interface) |
| `fuelUsageParams.atmosphericCurveMultiplier`, `.noFuelThresholdRatio` | C | `Scalar(NN)` | multiplier; ratio |
| `fuelUsageParams.atmosphericModifier` | C | `Curve` | as authored |
| `fuelUsageParams.fuelCostPer10KNewton.standardResourceUnits`, `.idleCost.standardResourceUnits` | C | `Scalar(NN)` | standard resource units (per 10 kN; per second, inferred) |
| `noFuelParams.` and `noFuelParamsLegacy.`: `angularAccelerationModifier`, `angularVelocityModifier`, `linearAccelerationModifier` | C | `Scalar(NN)` | multipliers |
| `noFuelParamsLegacy.linearMaxSpeed` | C | `Scalar(NN)` | m/s |
| `thrusterEfficiencyParams.` and `legacyThrusterEfficiencyParams.`: `atmosphericEfficiencyCurve` | C | `Curve` | as authored |
| `thrusterEfficiencyParams.` and `legacyThrusterEfficiencyParams.`: `maxSupportedAtmosphericEfficiency` (`sub_1447f8030`) | C | `Scalar(NN)` | ratio |
| `partDamageParams.dragDecreaseCoefficient`, `.liftDecreaseCoefficient`, `.rollTorqueCoefficient`, `.yawTorqueCoefficient` | C | `Scalar(NN)` | as authored |
| `partDamageParams.dragInfluenceMapping`, `.liftInfluenceMapping` | C | `Curve` | as authored |
| `ifcsCoreParams.bootWaitTime`, `.spoolUpTime` (`sub_1447f8030`) | C | `Scalar(NN)` | s |
| `ifcsCoreParams.stunThresholdGs` | C | `Scalar(NN)` | G |
| `speedProfile.angularVelocityLimiter`, `.linearVelocityLimiter` (`sub_144800730`) | C | `Enum` | — |
| `speedProfile.positiveLinearTimeToFullSpeed`, `.negativeLinearTimeToFullSpeed` | C | `Triple(NN)` | s |
| `speedProfile.` `coreOffRotationModifier`, `linearAccelerationRotationModifier`, `linearSpeedRotationModifier`, `powerAssignmentRotationModifier`: each `.enabled` | C | `Flag` | — |
| the same four: each `.mapping` | C | `Curve` | as authored |
| the same four: each `.smoothing` | C | `Scalar(NN)` | as authored |
| `speedProfile.proximityAssist.activationMappedRayRatioThreshold`, `.activationTime`, `.assignedSplineActivationTime` | C | `Scalar(NN)` | ratio; s; s |
| `speedProfile.proximityAssist.activationRotationSpeedThreshold` | C | `Triple(NN)` | deg/s |
| `speedProfile.proximityAssist.activationSpeedThreshold`, `.deactivationSpeedThreshold`, `.assignedSplineMinSpeed`, `.sphereTestMinSpeed`, `.targetTestMinSpeed`, `.targetTestSpeedThreshold`, `.velocityTestMinSpeed` | C | `Scalar(NN)` | m/s |
| `speedProfile.proximityAssist.assignedSplineMinDistance`, `.sphereTestMaxDistance`, `.sphereTestMinDistance`, `.targetTestMaxDistance`, `.targetTestMinDistance` | C | `Scalar(NN)` | m |
| `speedProfile.proximityAssist.sphereTestNumberOfClosestRays` | C | `Int(0..=2³¹ − 1)` | count |
| `speedProfile.proximityAssist.sphereTestDistanceSpeedMapping`, `.sphereTestMappingRayCount`, `.targetTestDistanceMapping` | C | `Curve` | as authored |
| `speedProfile.proximityAssist.proximityAssistActiveMessage` | X | — | localisation key |
| `turbulenceParams.groundTurbulenceEnabled`, `.windSpeedTurbulenceEnabled` | C | `Flag` | — |
| `turbulenceParams.cloudDensityMapping`, `.windSpeedMapping` | C | `Curve` | as authored |
| `turbulenceParams.cloudDensityTurbulenceAmplitude`, `.windSpeedTurbulenceAmplitude`, `.groundTurbulenceMaxAngAcceleration` | C | `Scalar(NN)` | as authored |
| `turbulenceParams.groundTurbulenceAltitudeMax`, `.groundTurbulenceAltitudeMin` | C | `Scalar(NN)` | m |
| `turbulenceParams.groundTurbulenceSpeedMax`, `.groundTurbulenceSpeedMin`, `.windSpeedMax`, `.windSpeedMin` | C | `Scalar(NN)` | m/s |
| `turbulenceParams.groundTurbulenceNoise.frequencies` | C | `Triple(NN)` | Hz (inferred) |
| `turbulenceParams.groundTurbulenceNoise.hurstIndex`, `.multiplier` | C | `Scalar(NN)` | dimensionless |
| `turbulenceParams.groundTurbulenceNoise.threshold` | C | `Scalar(Signed)` | as authored |
| `hudMessages.coreBooting`, `.coreOff`, `.coreOnline`, `.flightTestActive`, `.gForceResistance`, `.thrusterImbalance`, `.thrustersOffline`, `thrusterImbalanceMessage` | X | — | localisation keys (interface) |
| `hudMessages.coreOnlineTime`, `hudMessages.gForceResistanceTime` | X | — | how long a HUD message shows (interface) |
| `intoxicationModifierRef` | X | — | the pilot's state (an actor effect), not the ship's. Terminal: the declared type checked is a reference to `IntoxicationIFCSModifierParams` (nonzero on the Golem); the target is not walked |
| `modifiers`, `modifiersLegacy` | Z | — | must be the zero reference (all three ships); otherwise an extraction error until the referenced record is understood. Terminal: the declared reference type checked, the target not walked |

### `AeroSurface` (each of `IFCSParams.aeroSurfaces`; layout `sub_1447fc2b0`)

| Path | Class | Type | Unit |
|---|---|---|---|
| `name`, `size`, `offset`, `orientation`, `peakLift`, `criticalAngle`, `fullyStalledAngle`, `transformParentPartName` | S1 | — | as F2 (orientation in record order) |
| `detachParentPartName` | C | `Name` | — |
| `flatPlateSurface` | C | `Flag` | — |
| `flatPlateMultiplier`, `minLift`, `liftLevelFlight`, `negativeAoAMultiplier` | C | `Scalar(NN)` | multipliers; coefficients |
| `torqueMultiplier` | C | `Triple(NN)` | multipliers |

### `SCItemThrusterParams` (each fitted thruster; layout `sub_1447fd840`)

| Path | Class | Type | Unit |
|---|---|---|---|
| `thrustCapacity`, `thrustCapacityNew`, `thrusterType` | S1 | — | N; group |
| `minHealthThrustMultiplier`, `noFuelThresholdRatio` | C | `Scalar(NN)` | multiplier; ratio |
| `thrusterStrengthSmoothing` | C | `Scalar(NN)` | s (inferred) |
| `fuelBurnRatePer10KNewton` | C | `Scalar(NN)` | as authored (unit not established) |
| `fuelBurnRatePer10KNewtonRN.standardResourceUnits` | C | `Scalar(NN)` | standard resource units per 10 kN. An `SMicroResourceUnit` integer is divided by one million and rounded to `f32` |
| `onlyActiveInVTOL` | C | `Flag` | — |
| `shipIntegrityLossModifierCurve` | C | `Curve` | as authored |
| `gimbal.isFlex` | C | `Flag` | — |
| `gimbal.pitchAxis.` and `gimbal.yawAxis.`: `angleMin`, `angleMax` | C | `Scalar(Signed)` | deg, about the axis the field names (its frame not established) |
| `gimbal.pitchAxis.` and `gimbal.yawAxis.`: `speed`, `accel` | C | `Scalar(NN)` | deg/s; deg/s² |
| `gimbal.pitchAxis.` and `gimbal.yawAxis.`: `jointName`, `animation` | X | — | geometry joint and animation names; the pack has no joints, and the gimbal's frame is not established |
| `gimbalInteractionStateOverrides` | Z | — | must be empty (all three ships' thrusters); its element type is not classified, so a non-empty one is an extraction error until it is. Terminal: the declared type checked is `[ThrusterGimbalState]` (settled by PR 2 from the record schema: its members are `interactionState`, a weak pointer to `SInteractionState`, and `gimbalParams`, a `ThrusterGimbal`); the element type is not walked |
| `thrusterAnimDriver`, `nozzleAnimation` | X | — | presentation |
| `automateBackwashSize`, `toggleThrusterBackwash`, `thrusterBackwashAfterburnerMultiplier`, `thrusterBackwashMaxDensity`, `thrusterBackwashMaxResistance`, `thrusterBackwashMaxSpeed`, `thrusterBackwashSize` | X | — | the exhaust's effect on the surroundings, not the ship's motion |
| `signatureEmitterParams.activeSignature`, `.fullDecayTime` | X | — | detection signatures, not motion |

### `CapacitorAssignmentInputOutputDef` (referenced by the afterburner)

| Path | Class | Type | Unit |
|---|---|---|---|
| `inputOutputMapping` | C | `Curve` | as authored (`useLUT` true on the record read) |

## PR 2 implementation notes

What PR 2 found in the data (LIVE 4.10.201.48085) and how it read the brief where the code had to choose:
- **The three open items.**
  - `gimbalInteractionStateOverrides` is declared `[ThrusterGimbalState]` (Appendix A updated); it is empty on every
    fitted thruster of the three ships, so it stays Z.
  - **The C2's and the Gladius's curves** are the Golem's, point for point, and pass §5.3's admission
    (`scviewer-core/tests/aero_live.rs`). Three segments rely on `b² ≤ a c`, not two: `invertedPitchLift`'s first and
    third and `yawLift`'s first. All their coefficients equal the Golem's (§5.2's table).
  - **Appendix A's units** cannot be checked from the data (no record states a unit); the magnitudes agree with the
    inferred units (afterburner ramps 0.2–2 s, jerk times 0.15–0.5 s, decay rates 3–12, distances 5–250 m, speeds 1–100 m/s),
    and `torqueDistanceThreshold` is −1 on the Golem and the Gladius and 3 on the C2, so it stays `Signed` (a sentinel on two ships). The U
    fields' units are those §5.3's law settles; every other unit stays "as authored" or inferred, documentation only.
- **Polymorphic members.** `fuelUsageParams.idleCost`, `.fuelCostPer10KNewton` and `fuelBurnRatePer10KNewtonRN` are
  declared `*SBaseResourceUnit`, whose layout has no fields; every record holds an `SStandardResourceUnit`. The
  inventory names that concrete layout on a container row and checks each record's actual type against it, so a record
  of another type fails, as §5.2's stopping rule asks of a polymorphic member.
- **Containers are rows.** The inventory lists every struct the walk expands as a container row (its declared type and
  the layout it expands), so "every schema path the walk reaches has an entry" covers containers too.
- **Where admission runs.** §5.3's coefficient and curve admission runs when the model's parameters are decoded at
  session creation (`Rules::new`, as WP-F4's envelope bounds), not in `Content::new`, which does not know the model.
  A curve of more than 63 points is refused earlier, by the codec, with the section and the path.
- **One ppm above 10¹⁰** is not an `f32`: the U-field test uses the next `f32` above 10⁴ (10,000.000977, 10,000,000,977
  ppm); an S1 multiplier is tested one ppm above exactly.
- **The substitute's tag** becomes `SUB` version 2 with its requirement and behaviour change, like `REF`; its witnesses
  are re-baselined with the same tag-normalised comparison against PR 1's substitute run.
- **The re-baseline's earlier runs.** "F4's run" is read as the run before WP-F5 (`2c2105c`): WP-F4's cases at the
  registry encoding version 3 that WP-F3 introduced, since the encoding itself changed between WP-F4 and WP-F3. The
  corpus `grid-crossing` case flies at the grid's 2,000 km edge, outside the air, so it is tag-only; `body-spin` is the
  PR 1 case that changes in air. The flown crossing from 1,050 km is the acceptance run (`acceptance::round_trip`), which
  passes unchanged.
- **The capability query** keeps its fields: `hover` already answers the VTOL question (hold at zero airspeed in this
  environment), and at zero airspeed the law gives no force, so it remains the exact gravity test in air.
- **Constant-density convergence** runs the model and the shared integrator (`flight::integrate_velocity`, which
  `Rules::step` now calls) with a fixed sample, since no admitted body has a constant density.
- **The free fall's budget** is predicted from the oracle's own trajectory before the run: per tick, the airspeed's half
  mm/s squared into `q` (F5-7), half a mg/m³ (F5-10), the altitude's half µm (F5-1, F5-2), half a v-unit per rounded
  term (F5-8) and 10⁻¹² of the terms for binary64; the drag's contraction in velocity keeps a velocity error from
  growing, and the density's slope couples the position error back. Gravity is exactly `g₀` below 10 km.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f5-brief-terra.md`) | 11 (4 P1, 6 P2, 1 P3) | Revised: the body orientation tied to the host's advance-then-publish tick; the air's velocity carried into moving parent frames; an exact max-norm product bound in one `u128` product; crossings by end position to a fixed point, with chords defined; the combined boundary bound at admission; atmosphere cases, ranges and the density bound; curve admission with exact monotonicity; only `t = 0` admitted; `spin(+Z, −θ)` throughout and nonzero phases refused; contract amendments per PR and a trigger-and-consequence inventory; the speed of sound's units |
| 2 | Terra (`out/review/f5-brief-terra2.md`) | 5 (1 P1, 4 P2) | Revised: the atmosphere sample rejects positions per axis against `R_out` before squaring (vacuum outside); nested body grids must lie inside their parent's, and every refusal path of the crossing loop is defined and outside the guarantee; endpoint sampling declared as a policy with its omitted effects, F0's acceptance amended in PR 1; an exhaustive flight-field inventory (Appendix A) checked both ways by the archive test; every field type's encoding (raw `f32` bits for new fields, record order for triples), units, signedness and the checks at extraction and at decode |
| 3 | Astra (`out/review/f5-brief-astra3.md`) | 9 (2 P1, 5 P2, 2 P3) | Revised: `D_b` an admission bound on the max-norm only, the exit test exact (per axis, then `i128` squares), adjacent realisable bodies in place of an unreachable equality, the product predicate unit-tested at 2⁹²; every body grid a sphere ≤ 2⁴⁸ µm and a zero-period body tested; every `reframe` denial (depth, epochs) refuses a step, the `D_b` outcome however the entity got there; authored grid gravity bounded, a checked wind conversion with an atmospheric-vacuum fallback that keeps gravity; the inventory walk's terminal and expanding paths; archive equality by encoding with a lossy S1 witness; the substitute's damping in the body frame, `i128`, clamped and never hidden by a hold; the atmosphere and gravity spheres decided on s-unit squares before rounding; the induced-drag factor in metres |
| 4 | Astra (`out/review/f5-brief-astra4.md`) | 6 (1 P1, 4 P2, 1 P3) | Revised: the falloff radius from the exact s-unit norm rounded once and clamped to `[r₁, R_out]`, the direction in s-units, a slope term in the accuracy budget and the thin-shell test; one exit policy, the link's exact check alone beyond `D_b`, with a successful exit on the spin axis; the final angular-rate refusal and the `OutOfRange` skip outside the guarantee; exits and entries bounded separately, with an 18-crossing transfer; the substitute's damping clamped against the airflow the controller leaves; fixtures with legal operands, a helper-only predicate test and `position::MAX` |
| 5 | Astra (`out/review/f5-brief-astra5.md`) | 6 (1 P1, 4 P2, 1 P3) | Revised: the substitute's hold branch damps the airflow the hold keeps, so still-air hover holds, and moving air returns the hold's compensation with the impulse; non-reversal scoped to the body axes, with the rotation residual bounded and the 45° yaw case; the reference drag clamp against the lattice airflow, with the half-mm/s cases; F4's rotating-link test and corpus case updated in PR 1, keeping a denial; the widest offset a predicate-only fixture, the full link at `position::MAX` axially; the direction threshold `ρ_s > 2|g|` and gravity's use of F5-1 |
| 6 | Astra (`out/review/f5-brief-astra6.md`) | 5 (all P2) | Revised: the parent-axis reversal bound removed and the body-axis guarantee kept, with the 30° yaw drag case and a one-axis cap case; one aerodynamic evaluation order (mass conversion, each term rounded, drag clamped, exact sum, saturation) in F5-8 and the oracle, with the −0.6/+1.2 witness; the moving-air hold residual derived from the gravity norm and F4's rotation error, with the tilted case; PR 2 re-baselines the reference witnesses for the `REF` 2 tag and compares behaviour against F4; `Section` keeps its decoded schema, and a body-free schema-1 world is refused at admission |
| 7 | Astra (`out/review/f5-brief-astra7.md`) | 5 (4 P2, 1 P3) | Revised: the tilted-hold test with its wind and density, asserting the integrated change and labelling the standalone residual; the claimed recovery to the deadband replaced by the tracker's stated cycle, tested; the residual bound by projection onto the thrust box, with a tight-box case; oversized drag rounded in `f64`, converted saturating and clamped signed, with the minimum-factor extreme; PR 2's baselines split between the PR 1 run, F4 and new expected results; F5-8 for the per-step witnesses and an unquantised free-fall oracle; the register row scoped to body axes |
| 8 | Astra (`out/review/f5-brief-astra8.md`) | 4 (2 P2, 2 P3) | Revised: no intermediate lift clamp, lift added exactly to the clamped drag before saturation, with the opposing-force case saturating to +2⁴⁰; the combined-rotation gap at one v-unit per component (`√3` Euclidean), and the cycle asserted from tick 5; the projection bound kept unexpanded (`2⁻²⁷` remainder under §3.1's bound); tag-only ticks compared byte for byte after normalising the expected tags, with receipts |
| 9 | Astra (`out/review/f5-brief-astra9.md`) | 2 (1 P2, 1 P3) | Revised: the per-step oracle reproduces F5-8's binary64 operations bit for bit, with the 5 g witness at −4 v-units, while the free-fall oracle stays unquantised; the lift bound is 2¹⁰⁷ µm/s² throughout, with the 1,000 atm, 1 K extreme |
| 10 | Astra (`out/review/f5-brief-astra10.md`) | 2 (1 P2, 1 P3) | Revised: the binary64 expressions of steps 2–6 written out (conversions by division, the order of the squared-speed sum, the Bézier evaluation, the coefficients and the mass conversion) for F5-8 and the oracle, with the 9 mm/s witness at −40 v-units; the density bound corrected to 352,977.447… kg/m³ and asserted as 352,977,447,066 mg/m³; §4.2's density evaluation in binary64 too |
| 11 | Astra (`out/review/f5-brief-astra11.md`) | 3 (1 P2, 2 P3) | Revised: the curve evaluator returns a knot's stored y on equality with any knot before choosing a segment, bisecting only strictly between knots, with the three-knot witness (0, not +11); the mass cast's round-to-nearest-even above 2⁵³ stated in §5.4 and §6, with the 2⁵³ + 1 g witness; the pressure-floor fixtures as raw bits and the zero-height and zero-pressure outcomes matching the admission table |
| 12 | Astra (`out/review/f5-brief-astra12.md`) | 1 (P2) | Revised: the bisection returns `B_y(t)` at once when `B_x(t) − x` is within its stated binary64 rounding bound (exact equality included), and otherwise steps by the certain sign, in §5.3 and §5.4; Astra's segment is a per-step witness expecting 0 v-units on both targets |
| 13 | Astra (`out/review/f5-brief-astra13.md`) | 2 (1 P2, 1 P3) | Revised: the floating tolerance removed. Every bisection step is decided by the exact sign of `x(t) − x` in 256-bit integers, from the ppm control points, the dyadic parameter and the query's exact bits; an exact zero returns at once, otherwise 50 steps (a 2⁻⁵⁰ bracket, §8's tolerance) and `B_y` at the final dyadic midpoint. The `2⁻⁴⁹ S` bound and its "ulps" explanation removed. The non-dyadic-root witness (lift 0, not +31) and the Golem `yawLift` case at x = 0.1875 required in §8 |
| 14 | Astra (`out/review/f5-brief-astra14.md`) | 2 (1 P2, 1 P3) | Revised: steps 2–6 and the oracle now say every interior curve comparison is exact, from the original ppm integers, with binary64 only for knot comparisons and `B_y` (F5-11 and §6 match), with the (490000, 520000, 460000, 580000) witness at 0 v-units (−9 under binary64-converted controls); equality detected only at a tested midpoint, every other root given the final-midpoint bound, with the `3 · 2⁻⁵⁴` linear witness; the outside-range case removed, since correctly rounded knots keep the query inside the exact segment |
| 15 | Astra (`out/review/f5-brief-astra15.md`) | 0 | Both round-14 items confirmed resolved (0 v-units vs −9 reproduced; the `2⁻⁵²` / `2⁻⁵¹` linear witness reproduced); no new issue. **VERDICT: implement** |
