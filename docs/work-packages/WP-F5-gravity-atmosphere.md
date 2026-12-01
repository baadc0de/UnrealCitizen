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
2. **PR 2 — atmosphere and aerodynamics.** Pressure and density (§4); flight schema 2 (§5.2); `flight/aero.rs` folded
   into the reference model's step; the substitute model's use of the sample. Acceptance: free fall and terminal speed
   match the laws, the aero cases, the seam's exits, both targets equal.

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

**In the rules**, a body frame's orientation in its parent at universe tick `t` is

```
q(t) = q_epoch ⊗ spin(+Z, θ(t))
```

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
  2. the components `(0, 0, −sin h, cos h)` with `libm` (the pack sense, §2.2);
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
  fix `θ`). Our universe time is our own, so phase 0 at universe tick 0 is declared. F3's
  `rotation_phase_at_epoch` (`DeclaredConstant` 0) already says so. Register row.

### 2.3 Inside the body frame: carried, no inertial terms (declared)

An entity in a spinning body frame, or in any frame below it (the city, the hangar), moves in the body's coordinates.
No centrifugal or Coriolis term acts on it. The air co-rotates with the body (wind is zero in the body frame, §4.4).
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
- **Which tick.**
  - Stage 1 commands at tick `t`, and the stage-2 walk, use `q(t)`.
  - Stage 6 (§2.5) commits the state the next tick starts from, so it uses `q(t + 1)`.
  - Publications at tick `t` publish `q(t)` (§2.6).
- **The rotating-link bound, re-registered.** F4 bounds a rotating link by `|Ω| ≤ 2⁴⁰` and `|d| ≤ 2⁵²` separately
  (about 1,251 km). Hurston's grid reaches 2,000 km (7.2 × 10¹⁵ s-units, above 2⁵²), and a ship must be able to leave it.
  - What the arithmetic needs is the product: `cross_term` multiplies `Ω × d` (below 2⁹² when both bounds hold) by the
    constant 22,358,085 (below 2²⁵), keeping each product below 2¹¹⁷.
  - So F5 replaces the two bounds with **`‖Ω‖ · ‖d‖ ≤ 2⁹²` and `|Ω| ≤ 2⁴⁰`**, Euclidean, checked in `i128` squares as
    `sq_norm_within` does, for ship and body links alike.
  - Every link F4 admitted stays admitted. Hurston at 2,000 km uses 2⁷³·⁹ of the 2⁹².
- **Error of a body-link reframe.**
  - Position: F4's recurrence. One direction at 2,000 km is at most `3 · 2⁻³¹ · 7.2 × 10¹⁵ + √3/2` s-units, about
    2.8 mm.
  - Velocity: besides F4's terms, the rounded `omega` (relative 6.6 × 10⁻⁸ for Hurston) and the cross constant (below
    2⁻²⁴). At 2,000 km, where `Ωr` = 1,407.5 m/s, that is about 0.18 mm/s, once per crossing.
  - A unit test evaluates the bound per case.
- **Admission.** Content outside these bounds is refused at session creation:
  - a spinning body's grid radius is at most 2⁴⁸ µm (281,475 km), so its one-way reframe error is below 0.39 m, inside
    the crossing margin of §2.5;
  - its period is positive and at most 2⁵³ ms (F3's range);
  - sibling body grids in one parent are disjoint: `|c₁ − c₂| > r₁ + r₂`, checked exactly, per axis first and then in
    `i128` squares, as F3 §5.3 contains a point.

### 2.5 Grid crossings (stage 6, rule-generated)

Gravity follows frame membership (§3.1): a ship in the star frame inside Hurston's grid sphere would walk up past the
star and get no gravity. So a body's grid decides membership, at stage 6, for every entity kind:
- **Entry.** An entity whose frame is the parent of a body frame `B` enters `B` when its position, carried down `B`'s
  link at `q(t + 1)`, lies in `B`'s grid sphere (closed; F3 §5.3's containment). The test's carried position is the
  reframe's result, computed once, so an entity that enters is inside `B` by the same arithmetic.
- **Exit.** An entity in `B` leaves to `B`'s parent when its position is outside the sphere by more than
  **h = 1 m (declared)**: `|p| > r + h`, decided exactly in `i128` squares.
  - The margin exceeds the round trip's error bound for any admitted grid: 2 × 0.39 m at the 2⁴⁸ µm cap, 5.6 mm for
    Hurston. So an exit can never be followed by a re-entry unless the entity moves inward by at least `h − 2ε`, and
    no crossing chatters.
  - Hurston's gravity is zero beyond 1,080 km (§3.2), well inside the 2,000 km grid. So the band
    `r < |p| ≤ r + h` and the crossing itself see no gravity on either side.
- **One level per tick, bodies only.** Each tick tests at most one entry or one exit per entity: entry into a child
  body of the entity's frame, or exit from the body frame it is in. Lagrange-point, station and interior grids are not
  crossed by this rule; quantum arrival is F6's.
- **Commit.** Each crossing is an ordinary reframe (F1, F4's `carry`):
  - the membership epoch increments, and a ship's own frame follows with its epoch;
  - a reframe that would leave the admitted range is not committed: the entity stays in its frame, and the next tick
    tests again;
  - a crossing is visible in the publication as the entity's frame and membership epoch. F5 adds no event record; F6
    and F9 may add one.
- **Order.** Stage 6 runs in `World::advance` after every entity has completed stages 2–5. Each test reads only the
  entity's own state and content frames at tick `t + 1`, never another entity's, so the result does not depend on
  entity ids. Crossings are applied in persistent-id order.

### 2.6 Publication of a spinning frame

`UcFrame.orientation` of a spinning content frame is `q(t)` at the publication's tick. The layout is unchanged.
`UC_CAP_ENVIRONMENT` (16,384) tells a caller that content frames may turn between publications and that stage 6 may
reframe entities. The game places the body from each publication (F9). The RPC snapshot and `uc-bot` print it.

## 3. Gravity

### 3.1 The sample, from a stage-1 snapshot, and the client's grid rule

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
- **`t`** is `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` (DataCore; the client reads it at
  that field's offset, an inferred mapping; a console setting can override it). The
  `EntityClassDefinition.ProceduralEntity` class holds **0.0**. The extractor also reads Hurston's pivot for an
  instance override, and records which value applies.
- **The caller** multiplies an incoming pressure value by this factor.

**Interpretation: Declared.** Two things are open. The exponential term lacks `p₀`, and the source of the incoming value
was not found statically. F5 adopts

```
p(h) = p₀ · ((1 − t) · e + t · lin)      (atm), for h ≤ top
```

- This is the client's formula with its exponential term scaled by `p₀` and an incoming value of 1 atm.
- It gives exactly `p₀` at `h = 0` for every `t`, is continuous in `t`, and reaches `10⁻⁴ (1 − t)` atm at the top:
  10⁻⁴ atm when `t = 0`, the level `H` is defined for.
- **The literal reading,** the documented alternative, is `p_in · (e + (p₀ · lin − e) · t)`. With `p_in = p₀` it gives
  `p₀ (1 + (p₀ − 1) t)` at the surface, not `p₀`, whenever `t ≠ 0` and `p₀ ≠ 1`.
- **For Hurston,** with `t` = 0, both readings give `p₀ · e`. The difference is therefore not exercised unless an
  instance override is found.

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
- The speed of sound, `√(1.4 · p ÷ ρ)` (`sub_1447e7630`), is not used by the reference model's law (§5.3). It is listed
  so a later model has it.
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
- **Once per body at admission:** `p₀`, `T_base` and `t` from their raw `F32` bits (exact in `f64`); `top` from its `si`
  in µm; then `H = top_m ÷ libm::log(p₀ ÷ 1e-4)`.
- **Per sample:**
  1. `h` from the integer µm altitude (`r̂ − R`, floored at 0), converted exactly;
  2. `e = libm::exp(−h ÷ H)` and `lin = max(0, 1 − h ÷ top)`;
  3. `p = p₀ · ((1 − t) · e + t · lin)`;
  4. `ρ = p · 101,325 ÷ (287.058 · T_base)`;
  5. one half-away rounding to mg/m³.

  The operation order is fixed as written.

### 4.3 World schema 2 (kind 4, PR 1)

Today the fields the laws need reach the rules only as `Recorded { path, raw }`. A rule cannot pick one without
matching its path text, which is branching on names. So PR 1 adds **world schema 2**, a new `(kind, schema)` pair under
F2's rules. `Body` gains, as `Interpreted` values with their record paths:

| Field | Model (factor) → `si` unit | Raw | Provenance |
|---|---|---|---|
| `atmosphere_height` | `Kilometres` (10⁹) → µm | ALE `atmoParams.General.AtmoHeight` (decimal) | Sourced (`sub_142713e00`, `sub_142674580`) |
| `base_temperature` | `Kelvin` (1,000) → mK | `AtmosphereStateTemplate` state temperature (`F32`) | Sourced (`sub_143e71390`) |
| `pressure_linear_falloff` | `Fraction` (10⁶) → ppm, 0 ≤ si ≤ 10⁶ | `ProceduralEntityParams.Atmosphere.PressureLinearFalloffInterpolation` (`F32`), with its record and, if found, the instance override | Sourced (`sub_142674580`) |

- The surface pressure, surface gravity and decay altitude keep their fields. Their provenance notes change to
  Sourced, citing §3.2 and §4.2, which re-writes the world section and its digest.
- The remaining `Recorded` values (humidity, composition, the optical heights) stay as they are, unused.
- **Writer:** the extractor (`scviewer-core/src/world_pack.rs`). Schema 1 stays decodable, and a ruleset that requires
  schema 2 refuses it.
- **Tests:** the `Interpreted` model table gains `Kilometres` and `Kelvin`. The archive test, the parser fixtures and
  F3 §7's cross-target extraction cover the new fields.

### 4.4 Wind (Declared)

Zero. The body pivot binds a wind map (N7), recorded and unused in Phase 1. F0's seam carries wind "if one is
declared"; none is. Register row.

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

### 5.2 Flight schema 2 (kind 3; decided)

*Decided by the coordinator as the owner's delegate, 2026-12-01; the owner may object.* The reference aerodynamics follow
the client from data. So F5 adds **flight schema 2**, a new `(kind, schema)` pair in F2's format:
- **Contents:** everything in schema 1, plus the controller's
  `IFCSParams.atmosphericFlightParams.aerodynamicsParams` fields that §5.3's law reads:
  - `baseLiftCoefficient`, `baseDragCoefficient`;
  - `maxPitchLiftCoefficient`, `maxYawLiftCoefficient`, `maxPitchDragCoefficient`, `maxYawDragCoefficient`;
  - `liftInducedDragReductionFactor`, `landingGearDragCoefficient`, `stallSpeedModifier`;
  - the curves `pitchLiftCoefficient`, `invertedPitchLiftCoefficient`, `yawLiftCoefficient`, `pitchDragCoefficient` and
    `yawDragCoefficient`, each as its point list in record order;
  - plus the controller's `liftMultiplier` and `dragMultiplier` (already in schema 1).
- **Encoding (F2's rules):**
  - coefficients and multipliers in ppm, curve points as `(x, y)` ppm pairs, rounded half away from the record's
    `f32` widened to `f64`;
  - each field keeps its record path;
  - nothing is defaulted: a missing field is an error naming the ship and the path.
- **Not carried:** the torque and stability fields (`maxControlTorqueCoefficient`, `torqueCoefficient`,
  `stabilityTorqueDerivative`, `dampingTorqueDerivative`, `yawInducedRollCoefficient`, `maxInducedRollCoefficient`), the
  thrust modifiers, turbulence and effects. The reference model has no torque (§5.4).
- **Who changes what:** the writer (`scviewer-core/src/flight_data.rs`) and `uc-pack/src/flight.rs` gain the schema.
  Prep re-writes the three ships' packs, the prepared records and their digests.
- **Requirements:** the reference model (and the substitute) require `(flight, 2)` instead of `(flight, 1)`. A
  schema-1 pack is refused before play. The reference model's tag becomes `REF` version 2, so its checkpoints and
  rules identity change.
- **Tests:** the archive test reproduces every carried field against the records, and the cross-target decode
  re-encodes to equal section digests (F2 §2's exit, extended).

**The Golem's values** (`EntityClassDefinition.Controller_Flight_DRAK_Golem`), for orientation:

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
- **Airflow.** `u` is the air-relative velocity in the ship's frame: velocity minus wind, and wind is zero (§4.4).
  `q = ½ ρ |u|²`.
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
   follows:
   - a curve whose point count is not a multiple of 3 is refused at admission;
   - at `x` at or below the first knot's x, the first knot's y; at or above the last knot's x, the last knot's y;
   - otherwise, in the first segment whose knots bracket `x`, the cubic Bézier `(knot_k, out_k, in_{k+1},
     knot_{k+1})`, whose parameter is found by 52 bisection steps on its x component, and the y at that parameter.

   Any such evaluator passes through the knots. So every case evaluated at a knot (the free fall below) does not depend
   on this choice. `useLUT` (false on all five) is recorded.
3. **The induced-drag guard.** `L² ÷ (k² q)` with `L = C_L · q · liftMultiplier` is computed as
   `(C_L · liftMultiplier)² · q ÷ k²`. It equals the client's term wherever its guard `ε` is inactive, it is exactly 0
   at zero airspeed, and it needs no value for `ε`. A `liftInducedDragReductionFactor` of zero is refused.
4. **The gear** is retracted: F5 has no gear state, so `gear` = 0. F7 may add gear state, and with it this term.
5. **The mass** is the root part mass F2 carries (provisional in F2 §3). The client divides by the ship's physics mass.
6. **`stallSpeedModifier`** is carried, and unused by this law.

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
  - the airspeed input is `u` rounded half away to mm/s (row F5-7), capped at 2²⁴ mm/s (16.8 km/s) by F4's
    never-overshooting cap; above the cap, the force is that of the cap;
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
| F5-11 | curve evaluation (52 bisection steps) | stage 3 | none of its own; `f64` inside F5-8 | |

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
- **Spin.** The reflection identity of §2.2 on random axes and angles. The client's Cry quaternion maps to the pack's
  `−θ`. A body whose `spin_axis` is not +Z is refused.
- **Link bound.** The product bound admits every link F4 admitted (F4's tests unchanged) and a body link at 2,000 km. It
  refuses `‖Ω‖‖d‖` one above 2⁹². A body-link round trip's velocity error is within the stated bound.
- **Crossings** (F0 acceptance: "each frame crossing committed once").
  - **Model-independent** (scripted motion, a body entity): radial in through the sphere, a dwell in the 1 m band,
    out; a tangential pass along the boundary; an oscillation of ±0.5 m about `r`. Each crossing increments the
    membership epoch exactly once, the entity is never reframed twice in a row, and the corpus records the count.
  - **Flight-dependent** (the Golem, reference model): from the 1,050 km arrival radius out to 2,100 km and back. One
    exit and one entry, with the velocity across each within the bound.
  - A reframe that would leave the range is not committed. Checkpoint and restore in the band and across each crossing;
    swapped ids give the same result.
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

- **Density.** The values at the datum, Lorville, 10 km and the top against an independent oracle, with `t` = 0 and with
  a synthetic `t` = 0.5. At `h = 0` the result is exactly `p₀` for every `t`. Above the top it is 0 and
  `in_atmosphere` is false. Below the datum it is clamped to the datum.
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
  - a curve of 7 points, and a zero `liftInducedDragReductionFactor`, are refused.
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

| Row | Value | Provenance |
|---|---|---|
| Body spin | `q(t) = q_epoch ⊗ spin(+Z, θ)`, exact phase `1,000 t mod 60P`; one turn per `fRotationSpeed` real hours; a function of content and tick (no state) | **Sourced**: law, axis and sense `StarCitizen.exe 4.10.201.48085 sub_14270b070`, rate `class_1483bd990__vf252`; pack sense −θ by the reflection |
| Spin epoch | phase 0 at universe tick 0 | **Declared** (the client keeps no phase; our universe time is our own) |
| Spin axis | the body frame's local +Z; `planetAxis` must agree | **Sourced** (`sub_14270b070`); the agreement check declared |
| Carried in body frames | no centrifugal or Coriolis terms inside a body frame (Hurston: 0.495 m/s², and 0.28 m/s² at 200 m/s, left out) | **Declared** |
| Rotating-link bound | `‖Ω‖ · ‖d‖ ≤ 2⁹²`, `|Ω| ≤ 2⁴⁰` (replaces F4's separate 2⁵² offset bound) | **Declared** (re-registered from WP-F4) |
| Body admission | spinning grid ≤ 2⁴⁸ µm; sibling body grids disjoint; `|g₀| ≤ 2³⁰` µm/s²; `R_out ≤ 2⁴⁸` µm and within the body grid | **Declared** |
| Grid crossings | stage 6; entry inside the closed sphere, exit beyond `r + 1 m`; bodies only; one level per tick | **Declared** |
| Gravity: grid rule | a grid's own nonzero, non-inheriting gravity overrides; otherwise the parent's, rotated in; never added | **Sourced** (`class_148c51ff8__vf121`, `class_148c4d120__vf3`); amends WP-F3 §5.3 rows 4–5 |
| Gravity: the body grid's rows | the body law inside the grid within `R_out`; beyond it, the parent's; zero past the root | **Declared** |
| Body gravity law | full `fGravity` to `r₁ = min(R + decay altitude, R + AtmoHeight)`, then `((R_out − r) ÷ (R_out − r₁))²` to zero at `R_out`; falloff on | **Sourced**: `sub_142713e00`, `sub_14667f2f0`, `sub_14665de20`, `class_148c4ab80__vf5`; falloff default `sub_1426ec3f0` |
| Body gravity and decay units | m/s² and m | **Sourced** (the law above; previously declared, WP-F3) |
| Near-centre test | the client's `|d|²` against half its box height, not reproduced (only within about `√R_out` m of the centre) | **Declared** |
| Atmosphere membership | the nearest body ancestor's, through grids and interiors; no body ancestor is vacuum | **Declared** |
| Altitude | `max(0, |p − C| − R − offset)`, offset 0 | formula **Sourced** (`sub_142674580`); offset **Declared** 0 (`sub_1426744e0`'s flagged ±12 km field not found in data) |
| Pressure profile | `p₀ · ((1 − t) e + t · lin)`, `H = top ÷ ln(p₀ ÷ 10⁻⁴)`, `t` from DataCore (0.0) | terms **Sourced** (`sub_142674580`, `class_1483bd990__vf4_off72`, `class_1483bd990__vf254`); the interpretation **Declared** (the literal `p_in (e + (p₀ lin − e) t)` documented) |
| Atmosphere boundary | `in_atmosphere` up to `top`, vacuum above | **Declared** |
| Pressure unit | atmospheres | **Sourced** (`sub_143e71390`; previously declared, WP-F3) |
| Density | `ρ = p · 101,325 ÷ (287.058 · T_base)`; composition and humidity unused | **Sourced** (`sub_143e71390`) |
| Client constants | 10⁻⁴ atm at the top; 101,325 Pa/atm; 287.058 J/(kg·K); γ 1.4 | client constants, cited (`sub_142674580`, `sub_143e71390`, `sub_1447e7630`) |
| Wind | zero (the wind map recorded, unused) | **Declared** |
| World schema 2 | `atmosphere_height` (km), `base_temperature` (K), `pressure_linear_falloff` (fraction) | **Sourced** fields |
| Aerodynamics law | `q`, `α`, `β`, `C_L`, lift, drag with induced, pitch and yaw terms, from `AerodynamicsParams` | **Sourced** (`sub_1447ebed0`, `sub_1447fc6a0`, `sub_1447e7630`, `sub_1447b2cf0`) |
| Aero declared parts | lift along local +Z; the Bézier evaluator; the induced-drag guard by cancellation; gear retracted; root mass; `stallSpeedModifier` unused | **Declared** |
| Aero structure | linear only, no torque; compensated in the thrust box; zero in vacuum; 2²⁴ mm/s input cap; drag never reverses the airflow | **Declared** (no torque agrees with the client's function) |
| Flight schema 2 | `AerodynamicsParams` coefficients and curves in ppm | storage units (WP-F2's rules); **decided** by the owner's delegate |
| Aero surfaces | carried in the flight section, unused by the reference model; rotation order moot (≤ 1 non-zero angle on all 24) | — |
| Determinism | `libm` `f64` for `exp`, `ln`, `atan2`, `sin`, `cos`, each quantised once | **Declared** (F4's contract) |
| Rounding | rows F5-1 to F5-11 | **Declared** |

## 10. Owner questions

None open.
- **Flight schema 2** (the draft's question 1) was decided by the coordinator as the owner's delegate: the reference
  aerodynamics follow the client from data (§5.2). The owner may object.
- The declared items in §12 are choices the data cannot make. None of them changes F6's or F7's acceptance on the
  route.

## 11. Out of scope

- Our own atmospheric flight model, aerodynamic torque, VTOL capability and runways (D21, after Phase 1).
- The aero surfaces' use, and their rotation order (a later model's).
- The quantum leg, including whether gravity acts in transit, and its arrival frame (F6). F5's crossing rule is ready
  for an arrival inside the grid.
- Pad spawn, approach, touchdown and gear state (F7); gravity on walking bodies and the capsule motor (F8).
- Presentation: the HUD's altitude and atmosphere readouts, Mach effects, and the other effects (F9).
- Pressurised rooms, weather, turbulence and wind maps.
- Terrain-relative altitude (the coarse map is F7's, for clearance).
- Events for frame crossings (F6, F9, Phase 2).

## 12. What stays Declared

| Item | Section | Why the data cannot decide it |
|---|---|---|
| The spin epoch (phase 0 at tick 0) | §2.2 | the client keeps no phase; our universe clock is our own |
| Carried in body frames | §2.3 | a rules choice, as F4's for ship frames |
| The product link bound, admission bounds, the crossing margin | §2.4, §2.5 | properties of our lattice |
| The body grid's rows 1–2 and gravity past the root | §3.1 | how the planet's area maps onto F3's body grid |
| The near-centre test, left out | §3.2 | a units mismatch in the client, irrelevant where ships fly |
| Atmosphere membership through interiors | §4.1 | a rules choice |
| The altitude offset (0) | §4.2 | the flagged ±12 km field was not found in data |
| The pressure interpretation | §4.2 | the client's exponential term lacks `p₀`, and its incoming value was not found; identical to the literal reading on Hurston (`t` = 0) |
| The atmosphere boundary at the top | §4.2 | the exponential continues above it in the client |
| Wind zero | §4.4 | the wind map is out of Phase 1 |
| The lift axis, the Bézier evaluator, the induced-drag guard, the gear, the mass | §5.3 | not traced, or no state for it in F5 |
| No torque, drag non-reversal, input cap | §5.4 | the envelope controller; numerical safety |

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | | | |
