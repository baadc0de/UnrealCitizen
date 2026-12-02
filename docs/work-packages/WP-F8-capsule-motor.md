# WP-F8 — The Rust capsule motor: walking aboard in the canonical core

Phase 1, wave 2 (`docs/work-packages/WP-F0-phase1-plan.md`, row F8). Phase 0's Walking gate (WP-N4,
`viewer/verification/WP-N4.md`) passed its §6 criteria and failed the full brief: moving the whole exterior every frame
costs +20–22 % p99 frame time in outward views over terrain, and collidable exterior content cannot move with the
universe root (about 4.7 µs per body). That verdict selects the frame-local Rust capsule motor
(`docs/04-persistent-universe.md` §2.2). N4 also found that a linear 20 Hz observer misplaces a walker by 53 mm at the
ladder's exit clip, and that samples carrying velocity with Hermite interpolation keep it at 33 mm: walking samples
carry velocity.

F8 lands:
- the **walker**: an entity kind whose capsule, speeds and traversal come from the game's data, moved by a motor in
  `crates/uc-rules/src/walk/` in exact integer arithmetic on F4's motion lattice, in the frame of the ship, hangar or
  body it stands in (Part A);
- **frame membership** for walkers: ship ↔ hangar by the ship's physics-grid volume, with gravity from F5's
  environment sample and a ship's own grid (Part A);
- **doors and lifts** in the rules: pack apertures, their sensors and the C2's lift (its queue, doors and motion) as
  session commands and autonomous state (Part A); **seats** from the registrar's latest seat state and **ladders**
  (Part B). Unreal sends intents only, and every timing and geometry decision that changes canonical state is the
  rules';
- **walking samples** with velocity through a bounded per-actor ring, and the registrar's retention bounded with fixed
  caps (Part B);
- all of it for **one session** (Phase 1 is single-player): what only multi-session play needs is named in §18;
- **Unreal**: first person presents the canonical walker; CharacterMovement no longer moves the player in the game
  (Part B, PR 4).

**Acceptance (F0, row F8).** "Lift, ladder, door and seat automation green; ship → hangar frame switch with zero
stale-epoch applications; observer within 50 mm; registrar memory bounded over an hour."

**How this brief is organised (restructured in round 5).** Five design rounds re-checked four coupled PRs each time.
The brief now has two parts, after the precedent of WP-F6's PR 3 and WP-F4's PR 2 (scope fixed in the brief, design
reviewed before the PR starts):
- **Part A, designed for implementation (§1–§14): PR 1 (data) and PR 2 (the motor, doors and lifts).** Full numeric
  contracts, rounding rows, admission bounds, tests and register rows.
- **Part B, fixed scope, designed before PR 3 (§15–§17): PR 3 (seats, ladders, samples, the registrar) and PR 4
  (Unreal, after F9).** Requirements, the decisions rounds 1–5 settled, the interfaces Part A reserves for it, and the
  open design items, round 5's included. Its design is written into this brief against what PR 2 built and is
  reviewed before PR 3 starts; PR 4's part is reviewed again before PR 4 if F9 changed what it relies on.

Part A depends on nothing only Part B defines: in PR 2 every walker is in Walking mode (it is never seated, on a ladder
or in a transition), and every Part B code, mode, field and capability bit is reserved (§15.2).

**F0's exit check, by part.** It is met when Part B is done.

| F0 exit item | Part A delivers (Rust, PRs 1–2) | Part B delivers (PRs 3–4) |
|---|---|---|
| Lift automation green | the rules' lift (queue, doors, ground contact, motion) on the C2 pack, its reachability | the Unreal lift under the driver; the ported `c2-lift.ps1` sequence green |
| Door automation green | apertures, sensors, `UC_DOOR_ORDER`, deferred closes; reachability through doors | Unreal: mapped doors, the access policy, the cargo cycle, automation green |
| Ladder automation green | the ladder data (PR 1) | the ladder rules and their automation |
| Seat automation green | the seat data; the prepared start at a seat's exit end (PR 2) | the seat rules, pilot gating, their automation |
| Frame switch, zero stale-epoch applications | crossings, the walker relocation, `UC_WALK` fencing; the command half of the measure (§5.4) in Rust | the live path; the sample half of the measure |
| Observer within 50 mm | — | samples, the ring, the observer |
| Registrar memory bounded over an hour | — | retention, caps, the byte metric, the hour runs |

**Dependencies.**
- **F1** (merged).
- **F6's numbering** (WP-F6 at `fb72c9e`, §8, §13; rounds 5–7 confirmed F8's numbering against it), and F6's
  stage exclusions (§7.3: Transit, settled), which F8 keeps (§4.1). F6 lands first and
  takes pack section kind 6, world schema 3, command 21, event codes 64–71, ABI v3.3 (`UC_CAP_QUANTUM` = 32,768,
  `UcBuffers` and `UcPublication` 136 bytes), registry encoding 4, checkpoint v6, `RULES_VERSION` 4 and
  `UC_EVENTS_PER_TICK_MAX` = 196,992. F8 takes the next free numbers: kinds **7** (`actor`) and **8** (`interior`),
  commands **22–25** (23 reserved for Part B), no events (codes from 72 stay free), **ABI v3.4** (`UC_CAP_WALK` =
  65,536; `UC_CAP_WALK_GRANTS` = 131,072 reserved for Part B), registry encoding **5**, checkpoint **v7** (`UCN1CP07`),
  `RULES_VERSION` **5**; F6's event bound stays as it is. F8 reads no world section field of its own, so world schema 3
  changes nothing here. If F6's numbers change before it merges, F8 takes the next free ones.
- **F9** for Part B only: PR 3's registrar integration (incarnation-keyed seat and flight-control resources, WP-F1 §6)
  and PR 4 (the scenario bundle in the game's session, placed ships with their identity).

**Sources.**
- The code at `b3f1d64` (§1). WP-N4, WP-N5 and WP-N6 verification records; WP-P5 (lifts), WP-P6 (seats, ladders),
  WP-F1, WP-F4, WP-F5 and WP-F6 briefs.
- **DataCore, LIVE `4.10.201.48085`**: `EntityClassDefinition.Player` (`5287b146-fa24-49b8-8126-326164217c4f`) and the
  records it references (§3.1), read with `scviewer record` and `starbreaker dcb extract`. The player class is not
  gendered; `Player_Human_Male_Generic` and `Player_Human_Female_Generic` are AI classes with other values and are not
  used.
- **The client**, cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>`, for which fields it reads and where they go.
  The client's living-entity step (how those fields act per frame) has no strings and was **not** traced. Where F8
  needs a law the data names but does not define, it says so and declares one (§12). Every value comes from data; F8
  reads no client constant and no console variable.

**Provenance labels.** **Sourced**: the value is data and its role is the client's, cited. **Read**: the value is data
and its role is the existing Unreal implementation's reading (WP-P5, WP-P6), not verified against the client.
**Declared**: F8 chose it; §12 gives its trigger, consequence and test, §11 its register row.

## Deliverables, in order

Each PR builds, has its own exit, advertises only what it completes (§7) and does not need a later PR's code. Unbound
sessions (corpus, offline) accept every command of §7 from their caller.

**Part A — designed for implementation.**
1. **PR 1 — data.** Section kinds 7 `actor` and 8 `interior` (§3): the player's stances, speeds, inertia, slopes and
   jump; a ship's grid gravity, door timings, sensors, lifts (with their doors, gateways and carriage box), ladders
   (every field the runtime reads, the dismount variants) and seats (durations, the exit end at the attachment's
   initial state); an environment's grid. Writers, prep, `scenario-verify`, requirements, the archive test. Exit: §10
   PR 1.
2. **PR 2 — the motor, doors and lifts** (`UC_CAP_WALK`). The walker kind, its Walking state, encoding and restore;
   input; the motion law; locality, the broad and narrow phase; ground, steps, slopes, jump, stances; gravity in ship
   and environment frames; membership crossings with zero stale-epoch applications; `Place`; doors (`UC_DOOR_ORDER`),
   sensors and the lift's phase machine with its ground contact (`UC_LIFT_CALL`); the timer rule; reserved capacity;
   ABI v3.4 for what PR 2 publishes (the final `UcWalker` size with Part B's bytes reserved); the prepared start
   (`scenario-start`, which needs this PR's probe); the corpus; determinism; cost; reachability on the real C2 and the
   Golem (§2, §4–§9). Exit: §10 PR 2.

**Part B — fixed scope, designed before PR 3** (§15–§17).
3. **PR 3 — seats, ladders, samples and the registrar** (`UC_CAP_WALK_GRANTS`): `UC_SEATING`, transitions, seats,
   SeatPending and SeatHold, pilot gating; ladders; walking samples, the ring and the Rust observer; registrar
   retention, caps and retirement. Its registrar integration uses F9's incarnation-keyed seats.
4. **PR 4 — Unreal** (after F9): the walker driver, first-person presentation, lifts, ladders, seats and doors under
   the driver, the door access check, the grant subsystem, the automation and live-path runs,
   `viewer/verification/WP-F8.md`. Exit: F0's check.

Each PR updates the documents whose contract it changes (§14, §16) and the register rows it brings in (§11).

## 1. What exists (from the code)

- **Bodies are points.** `Kind::Body` (`registry.rs`) is "a point entity for walkers and props until F8" (WP-F1 §1).
  `Rules::step` (`lib.rs`) moves every entity by its velocity; only ships get a model step and contact. Bodies get
  F5's environment sample at stage 2 and ignore it (WP-F5 §3.1).
- **The capsule.** `contact.rs` has `Shape::Capsule { radius, half_segment }` (upright along the local +Z), a swept
  capsule found by two 56-step bisections in `f64` (`capsule`), `walk()` (sweep `Deck`, and `Hull` only when the
  start's axis is outside the vehicle's `Grid` volume), and `in_grid` (whether an axis **segment** meets the grid
  volume, binary64, with a 10⁻¹² separation threshold and no radius, `contact.rs:344`). Its public `Hit` rounds the
  distance to whole millimetres. The contact gate (WP-N6) uses them; nothing in a tick does. Each sweep scans every
  object and triangle with an AABB cull: the C2 pack has 60,381 triangles.
- **Ship contact.** `hull.rs` (WP-F4 PR 2) resolves a ship's hull box against its content frame's environment, with
  apertures at their pack's initial state, without a broad phase (WP-F4 §6 left it to F7, which has not landed).
- **Gravity.** F5's walk (`World::walk`) considers content frames only. A ship frame has no grid rule, so an entity
  inside a ship takes its parent's gravity, rotated in: in deep space, zero.
- **Relocation.** `World::relocate` carries position, velocity, orientation and angular velocity link by link and
  increments the membership epoch (checked), refusing untouched on any denial.
- **Positions** (`position.rs:17`): `i128` s-units per axis, admitted when the published millimetre fits an `i64`
  (up to about 2⁸⁵ s-units).
- **Lanes and subjects** (WP-F1 §2, `host.rs:562`): a command's duplicate lane is its header's `entity`, which is also
  its subject. `UC_DEMAND`'s subject is the ship and its payload carries the pilot actor, checked against
  `UcConfig.actor` in a bound session (`trusted_ok`, `host.rs:530-540`). The registrar's resource constants include
  `UC_DOOR` = 2 and `UC_LIFT` = 8 (`records.rs:29-36`).
- **Seats in the rules.** The ship's test seat (`Op::Claim`, `Op::Release`) is F1's arbitration fixture; the real
  seat authority is the registrar (WP-N5).
- **The registrar** (`ucsim/src/registrar.rs`, `uc-rules/src/grants.rs`) keeps every admission (`State::admitted`)
  and every terminal (`Grants::outcomes`) for its lifetime, and a lease row for every resource ever touched. Walking
  samples are registrar requests (`Resource::Pose`, `Action::Use(x_mm)`) at 20 Hz. The N1 gate run held 6,376–7,237
  requests; one hour of walking adds 72,000 per actor. Seat, door and lift keys are derived in the game from the ship
  id without its generation, so a re-created ship could inherit them (the F1 brief §6 gives the fix to F9).
- **Trusted input.** A bound session refuses `UC_PILOT` from callers; the host submits the registrar's latest
  FlightControl state itself as a system command, applied only when its epoch advances (WP-F4 §3, `host.rs:268-301`).
- **The tick counter** is checked: the host refuses the step after tick `u64::MAX` (`host.rs:291`).
- **Unreal.** `ASCFirstPersonCharacter` walks with CharacterMovement and literal "viewer defaults" (radius 34 cm,
  half-height 88 cm, step 45 cm, eye 64 cm above the capsule centre, `SCFirstPersonCharacter.h:30-47`); acceleration,
  braking, friction, jump, gravity and walkable slope are engine defaults. The C2 lift carries the player through
  CMC's movement base (`SCVehicleLifts.cpp:491-527`); ladders and seats set `MOVE_None`, move the actor from clip root
  motion and hand back with `MOVE_Walking` (`SCLadderRuntime.cpp:158-222`, `SCSeatRuntime.cpp:486-696`). Doors block
  through skinned collision. The walking sample is the frame-local X in mm (`UCGrantSubsystem.cpp:936-967`).
- **The game's session is the toy session** (`UCSimSubsystem.cpp:106`): no pack, no ship identity (F9's).
- **The pack** (`docs/pu/simulation-pack.md`) has the contact layers (`Hull`, `Deck`, `Grid`), apertures with open and
  closed triangles, and `Seat`, `Pad` and moving `Frame` poses. It has no lift, ladder, seat exit, door timing, ship
  grid gravity or player parameter. The C2's lift carriage is static `Deck` geometry at the hold (WP-P5 §4).

# Part A — designed for implementation (PRs 1–2)

## 2. The walker in the canonical state

### 2.1 Kind, identity and the single-session scope

- **`Kind::Walker` = 3** (ship 1, body 2). A walker's `content` is the ordinal of its `actor` section among the
  bundle's actor sections (zero-based).
- A walker's persistent id is its actor's id (`UcConfig.actor` in a bound session): one walker per actor.
- **Phase 1 is single-session** (WP-F0: every F8 exit check runs in one session). A walker, the ships it walks in, their
  doors and lifts live in **one** session; no other session holds or drives them. What only multi-session play needs is
  out of F8 (§18).
- Body entities keep F1's point behaviour. A walker is not a test-seat holder.
- **In PR 2 every walker is in Walking mode.** The other modes (Ladder, Transition, Seated, SeatPending, SeatHold) are
  Part B's; their codes are reserved (§15.2), and nothing in PR 2 can enter them.

### 2.2 The walker part, and its encoding

Present exactly when `kind` is `Walker`. The entity's own fields: `frame`, `membership`, `pos` (the **feet**: the point
on the capsule's axis at ground level, s-units), `vel` (v-units, frame-relative, the support's velocity included),
`orientation` (the yaw quaternion of `facing` about the frame's +Z, F8-3), `angular` (always zero, §5.2).

**Wire grammar** (registry encoding 5, little-endian, in this order). Fixed fields first, then optional parts, each
behind a `u8` presence tag (0 absent, 1 present) whose value the state fixes; restore refuses any other tag.

| Field | Type | Meaning and rule |
|---|---|---|
| `mode` | `u32` | 0 Walking; 1–5 reserved for Part B (Ladder, Transition, Seated, SeatPending, SeatHold). PR 2 restores only 0 |
| `stance` | `u32` | 0 Stand, 1 Crouch |
| `facing` | `u32` | yaw in µdeg, `[0, 360,000,000)`, from the frame's +X toward +Y |
| `grounded` | `u32` | 0 or 1 |
| `pose_epoch` | `u64` | the registrar's pose epoch for this actor; 1 at creation; nothing in PR 2 changes it (Part B's `UC_SEATING` does) |
| `jump_seq` | `u32` | the last consumed jump sequence |
| `discontinuity` | `u64` | incremented by `Place`; checked: at `u64::MAX` a `Place` is `DENIED` |
| `transition_seq` | `u64` | 0 in PR 2 (Part B's transitions increment it) |
| support | tag, then `section_kind u32` (1 vehicle, 2 environment), `owner u64` (the ship's persistent id for a vehicle section, the content frame's id for an environment section), `generation u32` (the ship's; 0 for an environment), `object u32`, `endpoint u32` (0 the object's rest triangles, 1 its open triangles), `triangle u32`, `support_vel [i64; 3]` (v-units, the walker's frame) | present exactly when `grounded = 1`. `(section_kind, owner, generation, object, endpoint, triangle)` names the triangle uniquely (finding r5-2's sweep; finding r6-2: closed triangle 7 and open triangle 7 of one aperture object are different supports); carriage triangles are objects of their vehicle section. `endpoint` is 1 only for an aperture-bound object that has open triangles; an object without them uses its rest triangles in both states (the rest-geometry fallback, `contact.rs:245`), so its `endpoint` is 0 |
| input | tag, then the latched `UC_WALK` fields (§7.2: move, facing, gait, jump sequence, crouch, `hold_ticks`), its `frame u32`, `membership u64`, `pose_epoch u64`, `latched_at u64` | present while latched; **cleared** at the start of stage 1 of the first tick `k` with `k − latched_at ≥ hold_ticks` (§6.4) and on a pose-epoch change |
| ladder, remount, transition, seat | one `u8` tag each | **0 in PR 2**; Part B defines their contents (§15.2) |

### 2.3 Frames and the commands a walker accepts

A walker lives in one frame: a ship frame (aboard), a content frame, or the root. Frames carry their children with no
inertial terms (WP-F4 §2, WP-F5 §2.3). A walker changes frame only through the **walker relocation** of §5.2, used by
membership crossings and `Place`; F5's body crossings also use it for walkers.

**Commands naming a walker in PR 2** (findings r3-7, r4-14). At execution a command naming a walker is checked against
this table; otherwise it is `DENIED` with result 0 (F1's plain outcome; F8 adds no tagged results):

| Command | Walking (PR 2) |
|---|---|
| `UC_WALK` with action none (input, latched) | yes |
| `UC_WALK` `Place` | yes |
| `UC_WALK` `MountLadder` | `DENIED` (Part B) |
| `UC_DESTROY` | yes |
| `UC_THRUST`, `UC_REFRAME` | `DENIED` |

The cells of Part B's modes are Part B's (§16 B1, B2). `UC_CLAIM` and `UC_RELEASE` (F1's test seat) keep their
admission rule: a bound session refuses them at admission (`trusted_ok`, `UC_BAD_COMMAND`) whatever their subject; in
an unbound session one naming a walker executes and is `DENIED` with result 0. Command 23 is not a known kind until
PR 3 and is refused at admission (`UC_BAD_COMMAND`). Tests (§10 PR 2): every cell, admission in both session kinds,
lane recovery of the receipt and restore after it.

### 2.4 Encoding, capacity and restore

- **Registry encoding version 5**, checkpoint **v7** (`UCN1CP07`), `RULES_VERSION` 5. A walker row is the common entity
  fields, then §2.2's grammar.
- **Ship rows: sparse, with ordinals** (finding r5-2). A ship row gains, after F6's quantum state, its aperture rows
  (§6.2), then its lift rows (§6.3). Each list is a `u32` count, then that many entries, each `ordinal u32` followed by
  the row's fields in the order §6.2 (§6.3) lists them. **Ordinals are strictly increasing and below the vehicle's
  aperture (lift) count; an entry is present exactly when its row differs from the initial row**, so equal states have
  equal bytes. Restore refuses an unsorted or repeated ordinal, an ordinal out of range, a count above the vehicle's
  total and an entry equal to its initial row.
- **Reserved capacity** (finding r3-14). `Create` of a ship is `DENIED` when the live ships' apertures would exceed
  **65,536** or their lifts **4,096** in total; every autonomous change then has its row. Checkpoint and publication
  maxima follow from the reserve. **Restore recomputes both totals from the restored live ships' vehicle sections**
  (finding r6-8), not from the sparse lists, and refuses a checkpoint above either: 65 ships of 1,024 apertures with
  every row initial is refused.
- **Golden encoding** (written from this specification): a grounded walker with an input latch and a support on a
  carriage triangle, one supported on an aperture's open endpoint, a crouched airborne one, all at the last usable value
  of `discontinuity`; a ship with a deferred
  door, a sensor window, a lift-bound gate's lift target and a lift in Closing. **A golden pair** differing only in the
  opened aperture (two ships at the same tick, one with only aperture 3 opened, one with only aperture 7) encodes to
  different bytes; each restores, and a contact query through each doorway finds the restored aperture open and the
  other closed. `UC_CHECKPOINT_MAX_BYTES` is re-derived and published.
- **Restore** (offline only: `uc_restore` refuses a bound session, `ucsim/src/lib.rs:709`) validates every field and
  tag. **The PR 2 walker invariants** (finding r6-8): mode 0; `pose_epoch = 1`; `transition_seq = 0` and every Part B
  tag 0; `angular = 0`; `orientation` equal to F8-3's quaternion of `facing`; velocity within ±2⁴⁰ per axis; the
  position admitted; `content` an existing actor ordinal; stance, facing and the ranges of §7.2. `grounded = 1` exactly
  with a support; a support naming a live owner with that generation and an existing, non-degenerate, walkable triangle
  **of its named endpoint**, whether or not that endpoint is in force at `K` (finding r6-2: a walker supported on an
  open ramp at stage 5 whose sensor window closes it at stage 6 is checkpointed legally; the next tick's revalidation,
  §4.3, drops the support); `endpoint = 1` only on an aperture-bound object with open triangles; a carriage triangle of
  an existing lift; `support_vel` within ±2⁴⁰. An input with `latched_at ≤ K` and `K − latched_at < hold_ticks`. The
  global reserves (above) and §6.2's and §6.3's per-row rules. Malformed-checkpoint tests change each field and tag by
  one unit; the reserve tests restore exactly 65,536 apertures and 4,096 lifts with all rows initial (accepted) and one
  ship more (refused).

## 3. Data (PR 1): the `actor` and `interior` sections

Two new kinds, each schema 1. Every value is a DataCore field or the decomposed package's, converted once (F8-1); the
writer never branches on an asset name and finds roles by component or record type. PR 1 also extracts what Part B
uses (the Ladder and Seated stance rows, ladders, seats); Part B may extend the ladder and seat parts (a new `interior`
schema), never changing what Part A reads (the grid, apertures, sensors, lifts and the seats' initial exit ends).

### 3.1 `actor` (kind 7): the player

Section id: the entity class name given to the writer (`Player`).

| Field | Source (LIVE 4.10.2) | Player value (record order) | Stored |
|---|---|---|---|
| stance rows | `SActorComponentParams.stancesDataRecord` → `ActorStanceConfig.ActorStanceConfig` (`49bb7208-…`), `stanceDimensions[]`, first matching row (§3.1.1) | Stand: `Stand_NoWeapon` (`e18854d2-…`); StandArmed: `Stand_Weapon_Relaxed` (`7dc2f78d-…`); Crouch: `Crouch` (`c1d8b755-…`); Ladder: `Ladder` (`60112033-…`); Seated: `Seated` (`b90b070f-…`) | row GUIDs |
| per stance: `size`, `heightCollider`, `groundContactEps`, `groundTraceSpreadSizes`, `capsuleAxis`, `pivot`, `viewOffset` | `ActorStanceDimensions` (layout `StarCitizen.exe 4.10.201.48085 sub_142f32530`) | Stand: (0.36, 0.36, 0.15), 1.1, 0.01, (0.25, 0.25), (0, 0, 1), (0, 0, 0), (0, 0.15, 1.69). Crouch: (0.37, 0.41, 0.05), 0.77, 0.01, (0.25, 0.25), (0, 0, 1), (0.1, 0.15, 0), (0, 0.35, 1.0). StandArmed: (0.36, 0.36, 0.15), 1.05. Ladder: (0.39, 0.41, 0.15), 1.05. Seated: (0.33, 0.33, 0.15), 1.2 | µm. **`size` and `groundTraceSpreadSizes` keep record component order** (they are extents, not positions); `capsuleAxis`, `pivot` and `viewOffset` are positions and go to the pack basis (record `(x, y, z)` → `(y, x, z)`, F2's convention) |
| per stance: `walkSlowSpeed`, `walkMidSpeed`, `walkFastSpeed`, `runSlowSpeed`, `runFastSpeed`, `sprintSpeed`, `defaultSpeed` | `stanceSpeeds[]`, first matching row (layout `sub_142f32870`) | Stand: `Stand_NoWeapon` (`754c284f-…`) 0.9, 1.4, 2.25, 3.4, 5.58, 7.2, 3.4 m/s. Crouch: `Crouch` (`242e7494-…`) 0.9, 2.1, 2.3, 0, 2.3, 0, 2.3 | µm/s |
| per stance: `strafeSpeedScale`, `strafeForwardSpeedScale`, `backwardSpeedScale`, `groundSlopeSpeedScale` | `ActorMovementModifiers.PlayerMovementModifiers` (`ebb58d66-…`), `baseModifiers.standing` / `.crouched` | standing 0.75, 0.75, 0.75, 0; crouched 0.7, 1.0, 0.7, 0 | ppm |
| `inertia`, `inertiaAccel` | `Player`'s `SEntityActorPhysicsControllerParams` (`physType`); copied to the physics engine's inertia slots by `sub_145b7d3b0` | 50, 50 per second | ppm of 1/s |
| `airControl`, `airResistance` | same; `sub_145b7d3b0` | 0, 0 | ppm; **admitted only at 0** (the airborne law has no air control or drag; another value is refused until a package implements it) |
| `maxClimbAngle`, `minFallAngle`, `minSlideAngle` | same; `sub_145b7d3b0` | 50°, 50°, 75° | µdeg |
| `Mass`, `maxVelGround`, `timeImpulseRecover`; per stance `groundContactEps` | same (`maxVelGround` is not passed on by `sub_145b7d3b0`) | 110 kg, 32 m/s, 1 s; 0.01 m | carried, validated (finite, ≥ 0), unused (§12) |
| `jumpHeight`, `useJump` | `JumpFallLandParams.ActorJumpFallLandPlayerParams` (`99e2b0d4-…`) | 0.5 m, true | µm, flag |
| default gait | `LocalPlayerSpeedThrottleComponent.PlayerSpeedThrottle` (`f2cdffc4-…`) `params.defaultSpeed` | `FastRun` | gait code (§4.2) |

#### 3.1.1 Stance selection

The client takes the first stance row whose `filterBy…` fields match the actor's state (list order is
specific-first). The writer evaluates the filters for five fixed states and stores the selected row with each: Stand
`{StanceState Stand, PoseState NoWeapon}`, StandArmed `{StanceState Stand, PoseState Weapon, AimStanceState Relaxed}`,
Crouch `{StanceState Crouch, PoseState NoWeapon}`, Ladder `{State Ladder}`, Seated `{StanceState Seated}`; every other
filter `Any`, `CharacterType` the player. A state that matches no row, or an unknown filter field, is an extraction
error. **PR 2 uses Stand and Crouch**; Ladder and Seated are Part B's; StandArmed is extracted so that owner question 2
(§13) changes no format (Declared: the walker is unarmed in Phase 1).

#### 3.1.2 Reading the stance dimensions (Declared)

The names are CryEngine's `pe_player_dimensions` (`sizeCollider`, `heightCollider`, `groundContactEps`; reflection
`sub_145b86550`), and `sub_145a0aa40` copies the stance's `size`, `heightCollider`, `pivot`, `groundContactEps`,
both spread sizes, `capsuleAxis` and a constant capsule flag into the physics dimensions. F8 reads them with
CryEngine's meaning, in record component order:
- a **capsule**, radius `size[0]`, half-segment `size[2]`, its centre `heightCollider` above the feet along
  `capsuleAxis`: Stand r 360,000, h 150,000, hc 1,100,000 µm (spans 590,000 to 1,610,000); Crouch r 370,000,
  h 50,000, hc 770,000 µm (spans 350,000 to 1,190,000). The crouched capsule is **wider** than the standing one, so
  neither contains the other (§4.7 checks both changes);
- a **leg gap** `g = hc − h − r` below the capsule that only the ground probe sees (§4.6): Stand **590,000 µm**,
  Crouch **350,000 µm**;
- `size[1]` (Crouch 0.41) and `pivot` (Crouch (0.1, 0.15, 0)) are carried and unused: their meanings are not
  established;
- `viewOffset` gives the eye (presentation only, Part B).

### 3.2 `interior` (kind 8): a ship's or an environment's walkable interior

Section id: the vehicle's (beside its `vehicle`, `flight` and `quantum` sections) or the environment's (beside its
`environment` section); one for every vehicle and every environment the writer packs (empty lists where there are
none). Object, aperture and pose references are ordinals into the same id's contact section, checked at decode.

| Part | Fields | Source |
|---|---|---|
| grid (vehicle) | gravity (µm/s², pack basis), `inherit` flag | `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`; read by the client's grid code, `sub_142785270`, `sub_142987550`). C2 (0, 0, −9.81) m/s², not inheriting |
| grid (environment; finding r3-3) | gravity, `inherit`, extent (`WholeFrame` or a box), with provenance; **a sphere extent, which the shared extractor can return, is refused** for an environment (spherical grids are bodies', WP-F5) | the environment container's own physics grid, read by the same extractor F3's world pack uses for a kept frame's grid (`scviewer-core` `world_pack`). The `c2_hangar` hangar (`hangar_xltop_001`) and both route hangars: −9.81 m/s² along their −Z, `WholeFrame`, not inheriting (the route hangars' values equal their world frames', WP-F5 §1). An environment without a grid: absent |
| apertures | per aperture of the contact section: `open_ticks`, `close_ticks`; **`origin`** (the door entity's origin, µm, pack basis; finding r7-11) | the decomposed package's clip that bakes that aperture's endpoints: its key count at its frame rate ÷ `SCItemDoorParams.DoorAnimationSpeed` (instance override, else class), in ticks rounded up (F8-1); 0 without a clip. `origin`: the door placement's translation, the point `SweepLiftLeg` tests against a leg's path (`SCVehicleLifts.cpp:452`, Read) |
| lifts (vehicle) | per entity whose class has `SCItemElevatorParams`: entity id; `MaxSpeed`, `EasingDistance`, `OpenWaitTime` (ticks, rounded up); **`QueueWaitTime` and `IdlingPeriod`** (ticks, rounded up; carried, validated, unused, finding r5-14's lift half); the carriage's objects (whose source placement is the carriage or one of its riders, by `parent_entity_id`) and their integer AABB at the rest stop; the carriage's gate apertures; the stops in chain order (positions, pack basis) with each stop's landing-door apertures; the gateway apertures with the stops whose legs pass them and the stops at which `Arrived at <n>` closes them; the rest stop | WP-P5 §4's `interiors[].lifts[]` and `interaction_links[]`. C2 `CRUS_Hercules_Lift_Platform` (`ea08b529-…`): 3.5 m/s, 5.1 m, 4 s; three stops at container z −14.65, −7.875 (rest), −0.5; gate, two landing doors, the belly hatch as gateway for legs to and from the ground stop, closed on arrival at 1 and 2 |
| door sensors (vehicle) | per proximity sensor bound to an aperture: its box (centre and half extents, µm, pack basis), the apertures it opens, its exit delay (ticks, rounded up) | the sensor entity's volume and `exitDelay` as DOORS-1 exports them (C2 `Door_Ship_Sensor_Proximity_1x1x1`: 1 m box, 0.5 s) (Read). A sensor bound to a lift-bound aperture is carried, reported by the archive test and ignored by the rules (§6.2) |
| ladders (vehicle; Part B uses them) | per ladder placement (finding r3-11): entity id; transform (origin at the bottom, axis up, facing); `height`; `autoMountable`; per end: `radiusWhenWalking`, `radiusWhenRunning`, `radiusOffset`, `approachAngle`, `facingAngle`, `remountDelay` (ticks, rounded up); `playerHorizontalOffset`, `mountClimbDistanceFromBottom`, `stopClimbDistanceFromBottom`, `stopClimbDistanceFromTop{Back,Left,Right}`, the top exits (back, left, right); `movementSpeedUpwards`, `movementSpeedDownwards`, `movementSprintUpSpeedScale`, `movementSprintDownSpeedScale`, `movementAcceleration`, `movementInertiaDecayRate` (rungs per second, per second², ratios); `userIgnoreStaticCollisions`; `animationTravelDistance` (rungs); the **climb loop's root rise over its whole length** (µm; the loop plays at speed 0 and is sampled by height, so it has no duration); per directed clip — `mount_bottom`, `mount_top`, `dismount_bottom`, and the six top dismounts `dismount_{back,left,right}_{left,right}` (exit direction × foot): its root displacement **and rotation** relative to the character root at its start (µm and quaternion, ladder basis) and its duration (`⌈clip length ÷ action speed × 60⌉` ticks, action speed > 0) | the placement's `ladder.definition` and `ladder.motion` as `SCLadderRecords.cpp` reads them (Read); the clips as `SCLadderRuntime.cpp` selects them (Read). C2 (WP-P6 §3): 7.25 m, right exit only, `approachAngleAtTop` 0; the right dismounts rise 2.10 and 2.13 m and move 1.06 and 1.65 m sideways |
| seats (vehicle) | per `Seat` pose: its id (the seat's port), the enter clip's duration, the exit sequence's duration (Deselect, Deploy and the exit clip), the **exit end at the seat attachment's initial state** (the attachment's authored transform composed with the exit clip's root displacement: µm and quaternion, pack basis) | the seat access records and clips as `SCSeatRuntime` selects them (WP-P6) (Read). Which attachment state applies during a seat's use is Part B's (open item r5-13); the prepared start (§8) uses the initial-state exit end |

### 3.3 Conversion

F8-1: a DataCore `f32` is converted from its exact value, half away from zero, once, at write time: metres → µm,
m/s → µm/s, rates and scales → ppm, degrees → µdeg. A **played** clip's duration is `⌈keys ÷ fps ÷ speed × 60⌉`
ticks, exact rational, with the action speed > 0 (the writer refuses a played clip at speed ≤ 0). The ladder's climb
loop is not played (speed 0, sampled by height, finding r3-11): only its whole-length root rise is stored. Each stored
integer keeps its record path (as F3's `Interpreted` values do).

### 3.4 Requirements and admission (every operand of §4–§6 is bounded here)

- **Requirements.** A ship requires `(interior, 1)` besides its model's and F6's pairs; a walker requires `(actor, 1)`;
  an environment section requires its `(interior, 1)`. Checked at session creation and at `Create`. Older bundles are
  refused (`UC_INCOMPATIBLE`) and re-prepared.
- **Environment grids.** Without a world section, `environment_frames` gives each environment's content frame the
  `GridRule` of its `interior` grid (finding r3-3; amends WP-F4 §6's fallback, which had none). With a world section, a
  frame that binds an environment keeps the world section's grid, and an `interior` grid that differs from it refuses
  the bundle (both come from one extractor).
- **Admission** (session creation; the refusal names the section and field):
  - speeds `≤ 10⁸` µm/s (100 m/s); direction scales in `[0, 10⁶]` ppm; `inertia`, `inertiaAccel` in `[0, 6 · 10⁷]` ppm
    (≤ 60/s); angles in `[0, 90°]`; `groundSlopeSpeedScale` 0 (§4.2);
  - stance radius in `[10,000, 500,000]` µm (at least 10 mm, so the touching class of §4.5 has a positive distance),
    half-segment in `(0, 500,000]` µm, `hc > r + h`, leg gap `≤ 2,000,000` µm, `capsuleAxis` exactly
    (0, 0, 10⁶) ppm for Stand, Crouch and Ladder; `jumpHeight ≤ 2,000,000` µm; spread sizes in `[20,000, 2,000,000]`
    µm (finding r6-10: the probe radius `r_g = min(spread) ÷ 2` is then at least 10 mm, like the capsule's, so the
    probe's touching class has a positive distance and a defined direction);
  - grid gravity ≤ 2³⁰ µm/s² per component (F5's bound);
  - per vehicle: ≤ 1,024 apertures (the C2 has 46), `open_ticks`, `close_ticks` ≤ 2¹⁶ (the writer refuses a
    `DoorAnimationSpeed` or clip frame rate ≤ 0); ≤ 64 lifts, each 2 to 64 stops strictly monotone along exactly one
    pack axis (no bends, Declared), `MaxSpeed` in `[1, 10⁸]` µm/s, `EasingDistance` in `[1, 10⁹]` µm, `OpenWaitTime`,
    `QueueWaitTime`, `IdlingPeriod` ≤ 2¹⁶ ticks, every leg's plan `N ≤ 2²⁰` ticks (§6.3, checked for every stop pair),
    carriage objects valid and disjoint between lifts, an aperture bound to at most one lift; **within one lift the
    gate apertures, the landing doors of all its stops and its gateways are pairwise disjoint sets** (finding r7-12: an
    aperture in two roles would be closed by one and opened by the other on the same leg; the refusal names the lift,
    the stop and the aperture); ≤ 256 sensors, half extents in `[1, 10⁸]` µm, exit delay ≤ 2¹⁶ ticks;
  - **every position in `interior`** — sensor box corners (centre ± half extents), lift stops and the carriage AABB over
    its travel, door origins, ladder transforms and seat exit ends — within ±2³¹ mm of the section's origin, the pack's
    own bound for contact points (finding r7-13), checked before any reach is computed, so the sensor reach `ρ_s` and the
    contact reach `ρ_c` (§4.4) are built from coordinates below 2⁵³ s-units with squares below 2¹⁰⁸ (`i128`);
  - ladders (≤ 64 per vehicle): height in `[1, 10⁸]` µm; `animationTravelDistance` in `[10⁵, 10⁸]` ppm (0.1 to 100
    rungs); the climb loop's root rise in `[10³, 10⁷]` µm, and the metres per rung `ρ = rise ÷ travel` at most
    `2 · 10⁶` µm; speeds in `(0, 10⁸]` ppm of rungs/s, `movementAcceleration` and `movementInertiaDecayRate` in
    `(0, 10⁸]` ppm of rungs/s², sprint scales in `[0, 2 · 10⁶]` ppm; the resulting climb targets ≤ 10⁸ µm/s;
    `playerHorizontalOffset`, the radii, `radiusOffset` and every clip root displacement ≤ 5 · 10⁶ µm; remount delays
    ≤ 2¹⁶ ticks; played clip durations 1 to 2¹⁶; a nonempty climb interval `stopClimbDistanceFromBottom < height −
    max(stopClimbDistanceFromTop over the allowed exits)` (at least one top exit allowed), and legal mount heights
    (`mountClimbDistanceFromBottom` and `height + mount_top`'s root rise both inside that interval);
  - seats: clip durations 1 to 2¹⁶; exit ends within 5 · 10⁶ µm of the seat per axis;
  - per contact section: ≤ 2²⁰ triangles (the broad phase's bound, §4.5); pack points within ±2³¹ mm of the section's
    origin (the pack's existing bound).

### 3.5 Writer, prep and archive test

- `scviewer sim-pack <vehicle>` writes `vehicle`, `flight`, `quantum` (F6) and `interior`; the environment pack writer
  writes `environment` and `interior` under the environment's id; `scviewer actor-pack <class> <out>` (new) writes
  `actor`.
- **The production path for a scenario without a world** (findings r6-1, r7-1). `c2_hangar` has no world section, and
  today's writer and **every reader** of the prepared record and its bundle assume a bundle only with a world. PR 1
  amends each one (WP-F10's contract, §14); the list is the whole set of readers in the game and in Rust:
  1. **The writer** (`SCPrepareCommandlet`, `:1154`) writes the actor pack (`SCPacks/<id>/actor.ucpack`, recorded as
     `actor { pack, pack_digest }`) and merges `bundle.ucpack` for **every** scenario, its inputs in this order: the
     world when there is one, each environment, each vehicle, the actor pack;
  2. **The game's record check** (`FUCPrepared::Problem`, `UCScenario.cpp:1321`, which normal prep runs on its
     candidate before accepting it, and the game at load): a bundle in every record (`Bundle.IsSet() == bWorld` goes),
     a world exactly when the definition names one, and the expected inputs `[world digest if any] + environments +
     vehicles + actor digest`, in order; the `actor` entry's path and digest;
  3. **The deep check** (`-run=SCPrepare -Check`, `Problem(Deep)`, which `package_showcase.ps1` runs): the same, plus
     `player_start` re-derived (§8);
  4. **`scenario-verify`** (Rust, `scenario_verify.rs:228`, `:309`, `:350`): a bundle in every record and a world
     only when the definition has one (the rule "a bundle exactly when a world" goes); an environment input is exactly
     its `environment` section **and its `interior` section** under the same id; a vehicle input is exactly `vehicle`,
     `flight`, `quantum` and `interior`; the actor input exactly one `actor` section; the bundle the concatenation in the
     order above; **the placement checks read the world section only when there is one** (the `expect("a bundle has a
     world")` at `:350` goes: a worldless record has no placements, and one with placements and no world is refused);
     `player_start` checked (§8);
  5. **`check_bundle`** (`world_pack.rs:813`, called by `sim-pack-merge` and `scenario-verify`) and **session
     admission** (`uc_rules::content`, `content.rs:371`, the `bundle_frames` path): a bundle without a world admitted
     through `environment_frames`; an `interior` section whose id names a vehicle section **or** an environment section
     (today every section of a ship-required kind must name a vehicle), one required for each; a bundle in which a
     vehicle and an environment share an id refused;
  6. the `/scenario` route (`UCRpcRoutes.cpp:310`) prints the bundle digest, now always present; the terrain, pad-set
     and world-pack tools read only bundles with a world and are unchanged; the game's session load is F9's and PR 4's
     (§16 B5), the replay header Part B's (r5-20).
  **Acceptance through that path**: normal prep (`UnrealCitizenEditor -run=SCPrepare -Scenario=c2_hangar`, likewise
  `golem_showcase` and `phase1_route`), then on **the same recorded bundle** the game's shallow check
  (`FUCPrepared::Problem`), the deep check, `scenario-verify`, and an offline session opened on that exact artifact (the
  record's bundle path and digest). PR 2's real-pack tests (reachability, the ground contact, the Golem walk-out) load
  the bundle through the record, never one assembled by a test.
- `crates/scviewer-core/src/actor_data.rs`, `interior_data.rs` extract; `crates/uc-pack/src/actor.rs`, `interior.rs`
  hold the codecs with `Section::validate` (the same checks at encode and in-memory admission).
- **Archive test** (`cargo test -p scviewer-core --test actor_interior -- --ignored`, at prep): every §3.1 value for
  `Player` (the five selected GUIDs included); the C2's grid, lift (stops, gate, landing doors, gateway, `OpenWaitTime`,
  `QueueWaitTime`, `IdlingPeriod`, carriage AABB), sensors (and any bound to a lift-bound aperture, reported), ladder
  (7.25 m, `autoMountable`, both ends' radii, `radiusOffset`, `approachAngleAtTop` 0, remount delays, right-only top
  exit, the climb loop's whole-length rise of 1.00 m with no duration, the six top dismount clips with the right exit's
  two foot variants' displacements) and seats (each exit end at the attachment's initial state); the environment grids
  of `c2_hangar`'s hangar and both route hangars (equal to the route's world frames); the Golem's and Gladius's
  interiors; each against `scviewer record` read independently; every aperture duration against its package clip.
- The prepared start is PR 2's (§8), since it grounds the pose with PR 2's probe (finding r4-16).

## 4. The motion law (PR 2)

`crates/uc-rules/src/walk/`: `mod.rs` (the step), `input.rs`, `ground.rs`, `sweep.rs`. F8-n are §9.1's rounding rows.

### 4.1 Where the walker steps in the tick

WP-F4 §1's order (as WP-F6 §7.3 extends it), with walkers last:
1. **Commands** (stage 1): `UC_WALK` latches input and executes its action; `UC_DOOR_ORDER` and `UC_LIFT_CALL` apply,
   with the apertures' effective targets re-evaluated at once (§6.2).
2. **Environment** (stage 2): F5's sample from the stage-1 snapshot for every entity F5 and F6 sample — walkers
   included (§5.1), ships in Transit and ships settled by a stage-1 abort excluded (WP-F6 §7.3).
3. **Ships and bodies** (stages 3–5, F6's stage 3q included), in persistent-id order, as today, with F6's columns.
4. **Lifts** run their phase machine (§6.3); the aperture targets they set apply at once, before their departure checks
   read them (§6.2).
5. **Walkers** (stages 3–5), in persistent-id order: each reads ships' end-of-tick poses, carriage offsets and
   aperture collisions for tick `k`, and only its own walker state. Walkers do not collide with each other (§18), so
   their order does not change outcomes.
6. **Crossings** (stage 6): F5's and F6's stage-6 steps as those packages define them — F5's body crossings for the
   entities F5 crosses (walkers through §5.2's walker relocation), F6's arrival or drop-out on a leg's last tick,
   nothing for a ship in Transit otherwise, nothing for a settled ship or an entity whose walk was `OutOfRange` (WP-F5
   §2.5) — then the walker membership crossings of §5.2, then the sensors and deferred closes (§6.2), whose collision
   changes are read from the next tick.

**Other packages' exclusions are kept** (finding r6-9). A walker whose own stage-2 walk is `OutOfRange` samples the
vacuum (the airborne law with `g = 0`) and skips **all** of its stage 6, F8's membership crossing included. F8's
walker crossings run after every F5 and F6 stage-6 step, so on a carrier's arrival tick a walker's tests see the frame
tree after the arrival: a walker aboard the arriving ship keeps its frame and membership (the ship's children ride
along, WP-F6 §7.3), its exit test reads only that ship's own grid, and an entry test reads the arrived ship's new link.
F8's **interior steps** — lifts (stage 4), sensors and deferral checks (stage 6) — are not among the ship stages F6
skips (its sample, model step, integration, contact and crossings): they run for every live ship, in Transit and
settled ones too (Declared), so door and lift timing aboard never pauses and every restore invariant holds on every
path.

### 4.2 Input to desired velocity

A latched input is **live** at tick `k` when `k − latched_at < hold_ticks` and its `pose_epoch` equals the walker's.
Its move, gait, crouch and jump sequence are relative to the walker's body, so they stay live across a membership
change (the relocation carries the facing). Its **facing** is absolute in the frame it named, so it applies only while
the latched `(frame, membership)` also equal the walker's. Without a live input the move is zero, no jump is taken and
the stance stays.

- **Gaits** 0 WalkSlow, 1 WalkMid, 2 WalkFast, 3 RunSlow, 4 RunFast, 5 Sprint; default from the actor (`FastRun` = 4).
  A zero speed falls back to the nearest lower nonzero gait, else `defaultSpeed` (Declared).
- **Direction** `m = (f, r)` ppm, each in `[−10⁶, 10⁶]`; if `f² + r² > 10¹²`, `m ← ⌊m · 10⁶ ÷ ⌈√(f² + r²)⌉⌋` (F8-4),
  so `|m| ≤ 10⁶`.
- **Direction scale** (Declared selection of Sourced scales): `f > 0, r = 0`: 10⁶; `f > 0, r ≠ 0`:
  `strafeForwardSpeedScale`; `f = 0, r ≠ 0`: `strafeSpeedScale`; `f < 0`: `backwardSpeedScale`.
- **Facing vectors** `F = (cos ψ, sin ψ, 0)`, `R = (−sin ψ, cos ψ, 0)` in ppm (F8-3). In the pack basis +X is forward,
  +Y right: a positive yaw turns right.
- **Desired velocity** (frame axes, v-units) `v_des = ⌊s · c ÷ 10⁶⌋ · (f F + r R) ÷ 10¹²` per axis, truncated (F8-4),
  `s` the gait speed in v-units (≤ 6 · 10⁹), `c ≤ 10⁶`. The rounded facing vectors are not exactly unit (at 45° both
  components of `F` are 707,107 ppm), so the bound is registered as it is (finding r6-14): each entry of `[F R]` is
  within 0.5 ppm of the exact rotation, so `|v_des| ≤ s · (1 + 10⁻⁶) ≤ 6,000,006,000 < 2³³` (full forward input at
  45° and 6 · 10⁹ gives about 6,000,001,857). No later bound uses `s` itself. `groundSlopeSpeedScale` is 0 in
  the data and is applied as "no slope scaling" (a nonzero value is refused at admission until a later package reads
  it).

### 4.3 One Walking tick, in order (finding r5-7)

Let `g` be the walker's gravity (µm/s², frame axes, §5.1), `g₀` the grounded flag at the tick's start, `v_old` the
stored `support_vel` (the support's point velocity at the tick it was recorded). All velocities saturate at ±2⁴⁰
v-units per axis (about 18.3 km/s; §9.2).

0. **Choose the law: support revalidation.** The **grounded law** runs when `g₀ = 1`, `g_z < 0` and the stored support
   is **valid** at tick `k`: its owner is live with the stored generation and is a member of the walker's contact set
   at `k` (§4.4); its triangle is still eligible — for an aperture-bound object with open triangles, **the stored
   endpoint is the one the aperture's collision selects at `k`** (an endpoint change invalidates the support, so a
   walker on a horizontal ramp that opens into a vertical endpoint cannot jump from it; finding r6-2); an object without
   open triangles keeps its rest triangles in both states, so its support survives the aperture's change; a carriage
   triangle's lift exists. Then `v_sup` is the support's **transport of the feet** this tick (§4.6, finding r7-10):
   `f₀` carried into the member's frame with the support's pose at the tick's start, carried back with its pose at the
   tick's end, minus `f₀` — a displacement in s-units, which is a velocity in v-units over one tick. The **transported
   starting feet** are `f₀' = f₀ + v_sup` (finding r7-5). Otherwise the **airborne law** runs, and the support is cleared,
   `grounded ← 0`: the walker was airborne, its support is gone (a door opened under it, its ship was destroyed or
   re-created, its member left the contact set), or gravity no longer pulls toward −Z.
1. **Grounded law.** `u = vel − v_old` (the velocity relative to the support it was stored against).
   - Horizontal: `u_xy ← u_xy + ⌊(v_des − u_xy) · k_i ÷ (6 · 10⁷)⌉` per axis (F8-5), `k_i = inertiaAccel` when
     `|v_des|² ≥ |u_xy|²` (squares in `i128`), else `inertia`. At 50/s a tick closes 5/6 of the gap; a gap of one
     v-unit rounds to one for any `k_i ≥ 30/s`, so the target is reached exactly; a rate `0 < k_i < 30/s` stops where
     the step rounds to zero, short by less than `3 · 10⁷ ÷ k_i` v-units; **`k_i = 0`** (admitted) changes nothing: the
     walker keeps its velocity relative to the support (finding r6-14; Declared — the data has 50/s). **The law is
     Declared** (CryEngine's reading of the two fields); the rates are Sourced.
   - Vertical: `u_z ← 0`.
   - **Jump.** If the input is live and its jump sequence differs from `jump_seq`, the sequence is **consumed**
     (`jump_seq` ← it) in every case; the jump happens when also `useJump` is set and the stance is Stand or Crouch:
     `u_z ← v_j = 60 · ⌊√(2 · |g_z| · jumpHeight)⌋` (F8-6) and `jumped ← 1`.
   - `vel ← u + v_sup` (always): a rider moves with **this tick's** support transport, so a rider of an accelerating
     carriage stays on it, a stationary rider on a rotating deck stays at its deck point (the transport follows the
     arc, where the instantaneous `Ω × r` would drift it outward, about 1.47 m a minute at 10 m and 30°/s), and a jump
     takes off with the carriage's takeoff-tick displacement. Gravity does not act this tick. **On release** (the next
     tick's airborne law) the walker inherits this `vel`, the tick's actual displacement.
2. **Airborne law.** `vel ← vel + g` (exact: µm/s² are v-units per tick). A jump sequence that differs is consumed and
   ignored. No input acts (`airControl` 0), no drag (`airResistance` 0). A grounded walker whose gravity stops pulling
   toward −Z (`g_z ≥ 0`) keeps the velocity it had, its support's included, plus `g`, and its live input stops acting.
3. **Move**: `d = vel` s-units, through collide and slide (§4.5).
4. **Ground** (§4.6), when `g_z < 0` and either the grounded law ran and `jumped = 0`, or the airborne law ran
   (whatever the sign of `vel_z`: a walker rising in its frame can be descending relative to a rising support, finding
   r6-4; §4.6's crossing test decides). Otherwise `grounded ← 0`, support cleared. A recorded support stores
   `support_vel` = its transport this tick of the committed feet (carried back to their start pose, then forward: the
   same transport §4.6 defines), so next tick's `u = vel − v_old` is the walker's own relative velocity.

**Witness.** On a flat floor at rest under −9.81 m/s²: `v_j` = 187,925,460 v-units (3,132,091 µm/s). The takeoff tick
moves `v_j`; each later tick adds `−9,810,000` then moves; the feet rise for 20 ticks by
`Σ_{i=0}^{19}(v_j − 9,810,000 i)` = 1,894,609,200 s-units (**526.280 mm**, 26.3 mm above the continuous 0.5 m), then
descend and land on the floor. From a carriage whose displacement at the takeoff tick `k` is `w_k` s-units, the
takeoff moves `w_k + v_j`, also on a ramp tick where `w_k ≠ w_{k−1}` (§10 PR 2).

### 4.4 The capsule, its contact set and locality

The capsule of the walker's stance: axis the frame's +Z, radius `r`, half-segment `h`, centre `feet + hc`. The
**contact set** of a walker in frame `W` at tick `k` (members, each a contact section, its layers and its link to `W`):
1. `W`'s own geometry: a ship frame's vehicle section (with that ship's aperture collisions and carriage offsets,
   §6.2–6.3), `Deck`, and `Hull` only when the capsule's axis segment is outside the ship's `Grid` volume at the
   tick's start (`contact::walk`'s rule, decided by §5.2's exact containment); a content frame's environment section,
   `Deck` and `Hull`, apertures at their initial state.
2. If `W` is a ship frame, its parent frame's geometry (as in 1), through the ship's link.
3. Every ship whose frame's parent is `W`, and, when `W` is a ship frame, every other ship whose frame's parent is
   `W`'s parent: its vehicle section with its aperture collisions and carriage offsets, `Deck`, and `Hull` unless the
   axis is inside that ship's grid; through the links.

Members are ordered 1, 2, then ships by persistent id. Another frame's geometry is queried in its own coordinates: the
query's start and displacement are carried down or up the links (F8-7), the capsule axis carried as a direction, the
hit normal rotated back. **A carry a link refuses refuses the walker's whole move for the tick** (position and velocity
unchanged, counted in `UcStatus`; Declared): the walker never moves through geometry it could not test.

**Locality rejection** (findings r3-5, r4-7, r5-9). **Every query of every shape** — the sweeps and zero-length casts of
§4.5, the ground probe and its vertical adjustment (§4.6), the stance clearance casts (§4.7), the grid tests (§5.2),
the door occupancy test and the sensors (§6.2), the lift's departure path and box cast (§6.3) and the prepared start's
checks (§8) — first tests **each member, mandatory ones included**, against the query in exact `i128` s-units, per axis,
before any squaring, rebasing or narrowing to `i64` or binary64:
- **an environment section** (a content frame's own geometry, as member 1 or member 2): the query's AABB in the
  section's frame against the section's **root AABB** (its BVH root, §4.5, in s-units);
- **a vehicle section** (the walker's own ship as member 1, a parent ship as member 2, a ship of member 3): each vehicle asset has a **contact reach** `ρ_c`, computed once at session creation: the exact
  ceiling of the largest distance from its pivot to any vertex of its `Deck`, `Hull` and `Grid` triangles, **both**
  aperture endpoints included, and of every carriage's objects at **every** offset of its admitted travel (the carriage
  AABB swept over its axis range from the lowest to the highest stop). The ship is rejected when any axis of the exact
  difference between the query's centre and the ship's pivot, both in the frame where the ship is a member (before the
  query is carried into the ship's frame), exceeds `B = ρ_c + e_q`, `e_q` the query's half extent on that axis;
- **a carriage**: its AABB at the tick's offset against the query's AABB in the carriage's ship frame;
- **a ship's sensors** (finding r6-6): §3.4 admits a sensor box outside the mesh's reach, so sensor queries use their
  own **sensor reach** `ρ_s`, the exact ceiling of the largest distance from the pivot to any sensor box corner, in place
  of `ρ_c`; then each box is tested exactly (§6.2).

The query's AABB is its start's pose ± its shape's extent (the capsule's `hc + h + r`, the probe sphere's `r_g`, the
carriage box), extended by its displacement or probe span; by admission (§3.4) and §9.2 its half extent is below 2⁵⁴
s-units. A member disjoint on any axis contributes nothing to that query, and its absence decides the query (no hit,
not inside, not occupied). A member that passes overlaps the query's box, so every point the narrow phase rebases
lies within 2³¹ mm plus the query's extent of the member's origin, and the rebased millimetre offsets of §4.5 are below
2³³ — wherever in F4's range (up to about 2⁸⁵ s-units) the walker stands. `HullBox::reach` is not used for walkers.

### 4.5 Sweeps

**Broad phase** (`uc-rules/src/broad.rs`, shared with F7; whichever lands first owns it). Static bounding-volume
hierarchies built once at session creation, outcome-neutral (finding r3-5):
- **partition first** (finding r6-6): every `Deck` and `Hull` object is assigned to exactly one tree **by carriage
  ownership before any aperture endpoint is inserted** — a carriage's objects (gate apertures included) to that
  carriage's tree, every other object to the section's tree — so a displaced gate exists only on its carriage, never as
  a ghost at the rest stop;
- **per contact section**, one tree over its non-carriage objects' triangles, with both endpoints (rest and open) of
  each aperture-bound object, each tagged with its aperture and endpoint; a query filters the tagged triangles by the
  aperture's collision at tick `k` (§6.2), selecting the open triangles when open (the rest triangles when the object has
  none) and the rest triangles when closed;
- **per carriage**, one tree over its objects (gate apertures' both endpoints tagged likewise) at the rest stop; a query
  is translated by minus the carriage's displacement (exact, one pack axis) and its hits translated back;
- `Grid` triangles have their own tree;
- nodes hold integer AABBs; a node with more than 8 triangles splits at the median of its triangles ordered by the
  integer centroid (the vertex sum) along the node's longest axis (ties to the lower axis), then by `(object,
  triangle)`; memory is at most `2n` nodes of 32 bytes plus `n` indices (`n ≤ 2²⁰`, §3.4); depth ≤ 64;
- a query returns every eligible triangle whose AABB meets the query AABB, in `(object, endpoint, triangle)` order.
**Tests**: every query of the trees against a brute-force scan; and the **complete contact query** (members, locality,
trees, filters, carriage transforms) against a brute-force query over every triangle of every member, for walkers on
the C2's open rear ramp beyond its hull box, beside a door in each state, on and under the carriage at the displaced
ground stop, **through the vacated gate position at the rest stop with the carriage displaced** (no ghost gate), and on
random and adversarial sections (one huge triangle, degenerate, coincident); **sensor occupancy** against brute force
for a sensor box outside the mesh's contact reach.

**Narrow phase** (`contact::capsule_cast`, new; the probe sphere is the case `h = 0`). A capsule (segment `c ± u h`,
unit axis `u`, radius `r`) translating by `d` meets a non-degenerate triangle at the earliest `t ∈ [0, 1]` with
`dist(segment(t), triangle) ≤ r`: the ray `c + t d` against `M = triangle ⊕ segment ⊕ ball(r)`. Let `n̂` be the
triangle's unit normal. `M` is covered by these features, each tested **on both of its sides**, in this fixed order:
1. **Planar features** (finding r3-4). Coplanarity is the **exact sign** of `u · n` (finding r6-7: the integer normal
   and the ppm axis, an `i128` product), never a tolerance. If `u · n ≠ 0`: the two triangle copies at `± u h`, each
   offset by `+r n̂` and by `−r n̂` (four planes), valid inside the closed copy (barycentric coordinates ≥ 0, binary64);
   however small `u · n̂`, the swept triangle has that nonzero thickness and the parallelograms of item 2 cover its
   sides. If `u · n = 0` (the axis lies in the plane, as for an upright capsule and a vertical wall): `triangle ⊕ segment` is a planar convex
   hexagon `H = conv{vᵢ ± u h}`, tested as the two planes `H ± r n̂`, valid inside `H` (its convex hull computed in the
   plane's 2D coordinates, point-in-convex-polygon in binary64).
2. The three parallelograms `edge ⊕ [−u h, u h]` (skipped when the edge is parallel to `u`), each offset by `±r` along
   its normal, valid inside the closed parallelogram.
3. The six edge copies (`edge ± u h`) and three vertex segments (`vertex ⊕ [−u h, u h]`) as finite cylinders of radius
   `r`, valid when the hit's axial parameter lies in `[0, 1]`.
4. The six vertex copies (`vertex ± u h`) as spheres of radius `r`.

Features meet at their boundaries (a parallelogram's edge is a planar feature's, a cylinder's end is a sphere's), so a
binary64 validity test near a boundary moves a hit between neighbouring features, which the oracle checks for
hit-or-miss and `t`.

**Cylinders and spheres by closest approach** (findings r4-9, r5-4), never by a quadratic's discriminant.
- **Operands formed exactly.** `w` (the ray origin relative to the axis line or the centre) and `e` (the ray direction),
  each with the axis component removed for a cylinder, are computed **exactly** from the integers — the rebased s-unit
  start and the integer vertices, `w_⊥ · |a|² = w |a|² − (w · a) a` for an integer axis direction `a`, in `I512` (§9.3)
  — and converted to binary64 once. No difference of large coordinates is formed in binary64, so a vertex far
  along an edge does not cancel into `w` (review r5's diagonal edge lost 4 · 10⁻⁷ mm that way).
- `t_c = −(w · e) ÷ (e · e)` and `m² = |w + t_c e|²` in binary64.
- **Outside the uncertain band** (`|m − r| > 10⁻⁶` mm) binary64 decides hit-or-miss over the line; a hit's parameter
  is `t_c − √((r² − m²) ÷ (e · e))` (`libm::sqrt`).
- **The ends of the cast interval are certified** (finding r7-3). Whether the entry root lies in the closed interval
  `[0, 1]` is decided exactly whenever the binary64 root lies within 2⁻³⁰ of 0 or of 1: the root is at most 1 exactly
  when the end pose is within `r` (`q(1) ≤ r²`, exact) or the closest approach comes no later than the end
  (`t*_c ≤ 1`, exact), and it is not before 0 by the start's contact classes. A certified-in root is reported as the
  certified entry below (at `t = 1`, the grid point `1 − 2⁻⁴⁰`); a certified-out root is no hit. So a 10 mm sphere swept
  from `(7, 14, 0)` to `(6, 8, 0)` mm toward a vertex at the origin, first touching exactly at `t = 1` (`6² + 8² =
  10²`), where binary64 gives `1.0000000000000002`, hits; one s-unit shorter, it misses. The same certification
  applies to planar features (the end pose's exact signed distance to the offset plane against `r`, by its sign and
  square) and to the parallelograms.
- **In the band** the decision and the parameter are exact (§9.3 gives every operand's proved width). The squared
  distance from the ray at `t` to the axis line (or centre) is a quadratic `q(t)` with rational coefficients from the
  integers, minimal at the exact rational `t*_c`. Its minimum over the whole line is decided in the skew-line form —
  `((O − V) · (d × a))² ≤ r² |d × a|²` for an axis through `V` along `a`, `|(C − O) × d|² ≤ r² |d|²` for a centre `C`
  — so no rational `t` is substituted (an exact tangent is a hit). The parameter is the **certified entry**
  `t = j · 2⁻⁴⁰` (F8-19): the largest grid point below `t*_c` with `q(j · 2⁻⁴⁰) > r²`, found by bisection on `j` with
  exact evaluations, so the true entry lies in `(t, t + 2⁻⁴⁰]` — for an exact tangent, the grid point just below it; an
  entry beyond 1 is no hit.
- **Finite features over their valid interval** (finding r6-7). A cylinder is finite: its axial parameter is linear in
  `t` and valid on an interval `I`. Its hit is its **entry root** (the earlier root of `q = r²`) **when that root lies
  in `I`**; a root outside `I` belongs to an end sphere, which is tested as its own feature and is reached no later (at
  `I`'s end the ray point lies on the end disc's plane, so its distance to the axis line is its distance to the axis
  endpoint). In particular **`q(0) ≤ r²`** — the start already inside the edge's *infinite* cylinder but beyond its
  finite piece (inside the finite piece the triangle is in the start's contact classes and not swept) — gives this
  cylinder no hit, and the end sphere decides. **Membership of the root in `I` is decided exactly, before the time is
  quantised** (finding r7-4): `I = [t_a, t_b]` has exact rational ends (where the axial parameter is 0 and 1), and for
  the convex `q` the entry root `t_e` satisfies `t_e ≤ t_b` ⇔ `q(t_b) ≤ r²` or `t*_c ≤ t_b`, and `t_e ≥ t_a` ⇔
  `t_a ≤ t*_c` and `q(t_a) ≥ r²` — rational comparisons and `q` at rational `t`, whose widths §9.3 proves; only a
  member root is then reported, as its certified entry. (Evaluating validity at a quantised time is wrong: review r7's
  sphere at height `r` crossing below a horizontal edge that ends at `x = 0`, with `d_x = 2⁴⁰ − 2` s-units and
  `x₀ = −(d_x + 1) ÷ 3`, is tangent at `x = −1/3` s-unit, inside the edge, while the grid point above it has `x > 0`, and
  the end sphere is strictly missed.) Outside the band the same exact membership test runs whenever the binary64 axial
  parameter at the root lies within 10⁻⁹ of 0 or 1. A sphere's start is never within `r` of its centre (that would put
  the triangle in the start's contact classes).

The earliest valid `t` wins; equal `t` within a triangle keep the earlier feature; across triangles and members, the
earlier `(member, object, endpoint, triangle)`. The normal is the feature's (the plane's offset direction, or the unit radial
direction from the cylinder axis or sphere centre to the hit), in ppm (F8-8). Degenerate triangles (zero integer
normal) are dropped at load.

**Contact at the start** (Declared; findings r2-5 and r3-12). At a sweep's start each triangle within `r + 10⁻⁹` mm of
the segment is classed by its distance `δ`, and **neither class is swept**:
- **penetrated**, `δ < r − 0.5 mm` (deeper than half the skin): it joins the **overlap set** and is left out, whatever
  the motion, so a walker inside a closed door's slab, under a carriage that moved onto it, or placed into geometry can
  always leave (and can pass through what it penetrates, §12);
- **touching**, `r − 0.5 mm ≤ δ ≤ r + 10⁻⁹`: its normal `n` is the direction from the triangle's closest point to the
  segment's (well defined, since `δ ≥ r − 0.5 mm > 0` by the admitted `r ≥ 10 mm`), independent of the motion; it blocks
  (a hit at `t = 0`) exactly when `d · n < 0`.
The class boundaries are decided exactly (the exact rational `δ²` against `(r − 0.5 mm)²` and `(r + 10⁻⁹ mm)²`)
whenever binary64 puts `δ` within 10⁻⁶ mm of a boundary; the blocking sign uses the exact rational direction between
the closest points (§9.3). A walker with a penetrated triangle is counted (`walk_overlaps`).

**Coordinates.** Each query, after locality (§4.4), rebases on the start's floor millimetre in the member's frame:
points `p − o` exact in `i64` then `f64` (`|p − o| < 2³³` mm), the start remainder `rem ÷ 3,600,000` and
`d ÷ 3,600,000` (one IEEE division each). Only `t` and the normal leave a query.

**Collide and slide** (at most 4 iterations, Declared):
1. If `d_i = 0`, stop. Otherwise sweep by `d_i` against the contact set less the overlap set.
2. No hit: move by `d_i`; stop.
3. A hit at `t` with normal `n`: back off **along the normal's projection**: `t' = max(0, t − 1 mm ÷ (|d_i| ·
   max(|d̂_i · n̂|, 10⁻³)))`; move by `⌊t' · d_i⌋` per axis toward zero (F8-9).
4. `x ← x − n (x · n) ÷ 10¹²` (F8-10) for the remainder `x = d_i − moved` and for `vel`; iterate.
After four iterations the remainder is dropped.

**The clearance guaranteed** (finding r3-12): after a move that ended at a hit with `t' > 0`, the capsule's distance to
that triangle is at least `r + 1 mm · min(1, |d̂ · n̂| ÷ 10⁻³) − 10⁻⁶ mm`; and after every tick no triangle outside the
overlap set is closer than `r − 0.5 mm` (the touching class keeps it there). Grazing travel (`|d̂ · n̂| < 10⁻³`) keeps
less than 1 mm normal clearance but never penetrates.

**The oracle** (finding r5-4): an independent implementation in exact rational arithmetic (`num-bigint` rationals in
the test crate).
- **Decision by exact minimisation.** The squared distance between the moving segment and the triangle — over
  `t ∈ [0, 1]`, the segment parameter `s ∈ [−1, 1]` and the triangle's barycentric coordinates — is a convex quadratic
  over a polytope. Its minimum is attained at the stationary point of one of the polytope's faces, so the oracle
  enumerates the faces (every consistent set of active bounds), solves each face's linear system exactly, keeps the
  feasible solutions and takes the least value: the exact rational minimum `D_min`, attained at `t_min`. Hit ⇔
  `D_min ≤ r²`; an exact tangent at any rational `t`, dyadic or not, is decided exactly. It shares no code with
  `capsule_cast` (no Minkowski features, no closest approach on lines).
- **Entry: the earliest time** (finding r6-7). `D(t)`, the minimum over the other variables at fixed `t`, is convex in
  `t`, and its minimisers form an interval (a sphere sliding at height `r` over a horizontal face attains `r²` over a
  whole stretch). The oracle takes **the earliest minimiser** `t_min`: on each face of the enumeration that attains
  `D_min`, the set of minimising `t` is an interval solved exactly, and the least `t` over those faces is taken. The
  entry `t*` is `t_min` when `D_min = r²`, else the least `t ∈ [0, t_min]` with `D(t) ≤ r²`, bracketed by exact bisection
  to 2⁻⁴⁸.
- **Agreement.** `capsule_cast` agrees on every hit-or-miss decision (no grazing exception); on `t`: in the band,
  `t < t* ≤ t + 2⁻⁴⁰`; outside it, `|t − t*| ≤ 2⁻³⁰ + 10⁻⁶ mm ÷ |d|`; normals outside the band within 10⁻⁶.
- **Cases**: 10⁵ random (arbitrary unit axes), and adversarial: **a wall-interior hit** (an upright capsule moving
  normally into the middle of a large vertical triangle, both sweep endpoints clear of it, the end on the far side);
  **the long grazing pass** (a 10 mm capsule passing a vertical edge at `10 mm + 1 s-unit`, starting 300,000 mm away and
  travelling 305,000 mm: a miss) and its matching hit at `10 mm − 1 s-unit`; **review r5's diagonal edge** (an edge along
  `x = y`, a capsule endpoint 10 mm above its plane, the start at `x = 2,000,000,000 mm`, `y = x − 1 mm − 1 s-unit`,
  travel `(100,000, 100,003, 0)` mm: an exact tangent at `t = (1 + 1/3,600,000) ÷ 3`, a hit with the certified entry);
  **an exact tangent at `t = 1/3`** (a squared distance `r² + (3t − 1)²` along the path: a hit at the non-dyadic
  minimum); **a face-grazing interval** (a sphere and a capsule end moving parallel to a horizontal face at height
  exactly `r`, entering across an edge: the entry at the edge, the earliest of the minimising interval; and starting
  above the face's interior: touching, moving parallel, never blocked); **a start beyond an edge's endpoint inside its
  infinite cylinder** (the end sphere decides); **review r7's endpoint hit at exactly `t = 1`** and its one-s-unit-short miss; **review r7's finite-cylinder tangent** at `x = −1/3` s-unit (a hit by the edge's cylinder, the end sphere missed); **an axis tilted from a face's plane by one ppm** (`u · n ≠ 0`, the
  four-plane branch); grazing at distance `r` exactly and `r ± 10⁻⁶` mm; motion parallel to a face, an edge and an axis; `u`
  parallel to the face and to each edge; zero-area triangles; starts in each contact class at every feature, and at
  each class boundary ± one s-unit; points at ±2³¹ mm from the rebase origin; every N6 capsule query of the contact
  gate. The pinned witnesses run on both targets.

### 4.6 Ground, steps and slopes

**Walkable triangles.** A triangle is walkable for an actor when its face normal, oriented to the walker frame's +Z,
makes at most the actor's `maxClimbAngle` (the stored value, never a constant) with +Z: `n · z ≥ c_a |n| |z|`, where
`c_a = libm::cos(maxClimbAngle)` in binary64 (a dyadic rational) and the comparison is exact in 512-bit integers, whose
width is proved for every admitted input (F8-2, §9.3; finding r6-5: 256 bits do not suffice). A table per
(actor, contact section) is built at session creation for the section's own frame; a member seen through a rotated link
is tested at query time with the carried +Z. `minFallAngle` and `minSlideAngle` are carried and unused (Declared).

**The ground step** (step 4 of §4.3; findings r3-12, r4-2, r5-3, r5-8, r7-5), with `f₁` the feet after collide and
slide and `f_s` the **reference start**: under the grounded law the transported starting feet `f₀'` (`f₀` carried with
its valid support over the tick, §4.3 step 0), under the airborne law `f₀`. The step limit measures only the climb
**beyond** what the support itself did: a rider standing on a carriage cruising up at 40 m/s (667 mm a tick) moves with
it and is measured from where the deck took it, not from where it stood.
1. **Probe: one multi-hit query over the intended interval.** A sphere of radius `r_g = min(spread) ÷ 2` (125,000 µm
   for Stand, Declared reading; at least 10 mm by admission) sweeps straight down the frame's −Z at `f₁`'s horizontal
   position, its lowest point from `top = max(f_s_z, f₁_z) + g + 1 mm` down to `bottom = f₁_z − g` under the grounded
   law (stairs down), or to `bottom = f₁_z` under the airborne law (the tick's fall is already between `f₀_z` and
   `f₁_z`). Its span is `top − bottom ≤ 2g + 1 mm + |f₁_z − f_s_z|` (F8-11). **The upper endpoint** (finding r6-10): the
   extra millimetre puts a tread exactly at the step limit (`c_z − f_s_z = g`, inclusive) below the start, so it is met
   at `t > 0`. Contacts at `t = 0` are ignored and lose nothing: a triangle the sphere touches at the start has its
   contact point at or above the sphere's lowest point, `c_z ≥ top > f_s_z + g`, which the grounded step limit refuses
   and the airborne crossing (`h₀ < −τ`) never accepts. The query returns **every** eligible triangle's own earliest
   contact in the span: its `t > 0` (§4.5's narrow phase per triangle) and its **contact point**
   `c`, the point of the triangle closest to the sphere's centre at that `t`. Contacts are **grouped** — the same `t`
   within 10⁻⁹ and `c` within 1 µm: a face, or the triangles sharing an edge or vertex — and the groups are ordered by
   `t`, then by their lowest `(object, endpoint, triangle)`.
2. **Candidates, decided per triangle** (finding r7-9). A triangle of a group **passes** when it is walkable and:
   - **grounded law — the step limit on the actual contact** (findings r4-2, r7-5): `c_z − f₀'_z ≤ g` (Stand 590 mm,
     Crouch 350 mm), so a 591 mm tread is refused at its edge as on its face, from any approach offset, and a deck that
     carried the rider up is not a step;
   - **airborne law — crossed by the feet, relative to that triangle's support** (findings r5-3, r6-4): let `h₀` be the
     height of `f₀` above the triangle's plane **at its support's pose at the tick's start** (the member's link and
     carriage offset after stage 1, before any stage-3–5 motion), and `h₁` the height of `f₁` above the plane **at its
     pose at the tick's end** (as the probe sees it), each along the walker frame's +Z, `f₀` and `f₁` carried into the
     member's frame by the respective link (F8-7). It passes when the plane faces up at both poses (`n · z₀ > 0` and
     `n · z₁ > 0`; finding r7-8: a deck that was vertical or reversed at the tick's start, rotating through vertical,
     does not pass this tick, so `h₀` never divides by zero, Declared), `h₀ ≥ −τ`, `h₁ ≤ 0` and `h₁ ≤ h₀` (the feet do
     not rise relative to the plane), `τ = 1 mm` (Declared: it covers the feet's rounding at a relocation and F8-11; the
     relocation error is micrometres, WP-F3 §6), each comparison exact on the carried points (§9.3).
   The group is a **candidate** when any of its triangles passes; the recorded support is the **passing** triangle
   least by `(member, object, endpoint, triangle)` — so two supports that coincide at the tick's end after approaching
   from different heights or speeds give the one the feet actually crossed, whatever their ordinals. The
     motion is the walker's relative to the support, so a rider that crosses into the hangar frame off a platform
     rising at 2 m/s, moving up 30.6 mm while the platform rises 33.3 mm, lands on the next tick (`h₀ ≈ 0`,
     `h₁ = −2.725 mm`); for a static support both poses coincide. An airborne walker lands only on a surface its feet
     passed this tick — after a jump, a fall or a relocation — never on one up to a leg gap above them.
   The contact is the **first candidate** in group order. **Groups that are not candidates — non-walkable, too high,
   not crossed — are passed over and never end the search**, so refusing a higher contact never discards a valid
   lower support (finding r5-3: standing feet beside a tread edge keep the floor under them). A lower candidate found
   through a passed-over surface is still reached only if the capsule's own vertical adjustment (step 4) is clear.
3. **Support height at the committed feet** (finding r5-8). The target height of the feet is
   `z* = max(bottom, min(c_z, z_p))` (F8-11), `z_p` the support triangle's plane height at `f₁`'s horizontal position
   along +Z (exact rational from the integer vertices, then rounded). On a planar walkable face the probe touches
   uphill of the feet, so `z_p ≤ c_z` and the feet go onto the plane, not to the contact point (on a 45° plane
   `c_z − z_p = r_g sin θ tan θ` = 88.4 mm); at an edge, where the plane continues past the triangle, `min` keeps the
   feet at or below the contact; `max` keeps them in the probed span. The step limit of step 2 stays on `c_z`, so the
   feet's own climb `z* − f₀'_z ≤ c_z − f₀'_z` is within it too.
4. **Vertical adjustment and commit.** The capsule sweeps from `f₁` to `(f₁_xy, z*)` along ±Z (§4.5's cast):
   - **unobstructed**: the feet reach `z*`; `grounded ← 1`, the support recorded with its transport of the committed
     feet (§4.3 step 4), `vel_z ← support_vel_z`;
   - **obstructed going down**: the feet stop at the obstruction; a walkable obstructing group is the support at those
     committed feet; otherwise `grounded ← 0`;
   - **obstructed going up, grounded law** (a ceiling or overhang above the step): the step is not committed. The
     tick's own move is undone (the feet return to `f₀'`, where the support carried them; the horizontal velocity
     relative to the support is set to zero) and **one rollback probe** runs at `f₀'`: steps 1–4 with `f₁ = f₀'` and the
     grounded law, re-validating the support there (a support that moved or was destroyed during the tick is not kept,
     finding r4-15). Its outcomes are final: unobstructed or obstructed going down as above; **obstructed going up again
     → blocked**: the feet stay at `f₀'`, `grounded ← 1` with the rollback's candidate as the support (the capsule cannot rise onto it, so the walker
     stands where it is), counted (`walk_blocked`); no candidate → `grounded ← 0`. No further probe runs;
   - **obstructed going up, airborne law**: blocked likewise at `f₁`: `grounded ← 1` with the candidate as the support,
     counted. The walker stands below a support it cannot rise onto instead of falling past it; the next tick's
     grounded law finds the same support within the step limit and stays blocked until the obstruction clears.
5. **No candidate**: `grounded ← 0`, support cleared; the walker falls from the next tick.

So a support is recorded only with the feet at their committed position, at or below the support's height there. The
walker steps up onto a walkable top within the leg gap when its capsule fits above it, and steps down within it. A
narrow ledge supports the walker when the probe sphere finds it (a 0.25 m foot, Declared). On a walkable slope the
horizontal move and the probe keep the feet on the plane (the data's `groundSlopeSpeedScale` is 0); a non-walkable
surface supports nothing, and an airborne walker beside it falls unless a candidate lies within the probed span below,
which its capsule's vertical adjustment must reach unobstructed.

**Support transport** (finding r7-10), always in the walker's frame and taken at the feet. A support has a **pose at
the tick's start** — its member's links after stage 1 and, for a carriage triangle, the carriage's offset before
stage 4's settling (§6.3) — and a **pose at the tick's end** — the links after stages 3–5 and the offset after
settling. The transport of a point `p` is `p` carried into the member's frame with the start pose and carried back
with the end pose, minus `p` (F8-7 each way): the exact displacement of the deck point under `p`, rotation included,
not the instantaneous `v_s + R v + Ω × R r`. For member 1 of a content frame it is zero; for member 1 of a ship frame,
the carriage's displacement along its axis (zero off the carriage); for a ship seen from its parent (members 2 and 3),
the ship's translation and rotation over the tick. A stationary rider on a deck rotating at 30°/s 10 m from its pivot
returns to its deck point after a full turn. A rider that relocates to the hangar at the ground stop carries its
velocity (F4's point velocity at the relocation, §5.2) through the relocation; the next probe in the hangar frame
derives the new support's transport; a walker on a moving ship's exterior is carried. A carry the link refuses, or a
result beyond ±2⁴⁰ per axis, refuses the move (§4.4).

### 4.7 Stances

The live input's crouch flag selects Crouch while held. **Either change** happens only when the new stance's capsule at
the current feet touches no triangle of the contact set (a zero-length cast after locality, every distance `> r`,
decided exactly in the band, §9.3); otherwise the stance stays and is retried next tick. `StandSquashed` is not
modelled.

### 4.8 Zero and tilted gravity

- `g_z ≥ 0` (zero gravity, or none pulling toward −Z): the airborne law (§4.3 step 0), no probe, no jump;
  `grounded ← 0`; collide and slide act.
- `g` not along −Z with `g_z < 0`: the capsule stays upright in the frame; the probe runs along −Z; the grounded law
  ignores `g` (its horizontal part included), the airborne law adds all of it.
Every walker frame on the route has gravity along −Z (the hangar grids, the C2's grid). Both cases are Declared and
tested (§10).

### 4.9 The motor in PR 2

The motor runs every walker (all are in Walking mode in PR 2). Part B's modes stop it for the walkers they hold (§16).

### 4.10 `Place`

`UC_WALK`'s action `Place` (§7.2). The target frame must be the walker's frame, its parent, or a ship frame whose
parent is one of those, the position admitted, the facing given. It is a **walker relocation** (§5.2) to the target
pose, not a carry: membership `+1` (checked; exhausted → `DENIED`), `vel ← 0`, `grounded ← 0`, Walking, Stand,
`discontinuity += 1`, support cleared. Any later command naming the old `(frame, membership)` is `STALE`. It serves
automation teleports and respawns; the scenario start is a `Create` at the prepared start pose (§8).

## 5. Frames: gravity and membership

### 5.1 Gravity in ship frames (amends WP-F5 §3.1)

F5's walk gains one row for a **ship frame**: if the ship's `interior` grid has a nonzero, non-inheriting gravity, the
source is that grid with that vector, in the ship's frame, over the whole frame (a walker is in the frame only while
inside or within its exit band, §5.2). Otherwise the walk continues to the parent. The client's grid rule (Sourced)
applies unchanged. A walker aboard the C2 has −9.81 m/s² along the C2's −Z in a hangar and in deep space. A ship parked
in another ship's frame takes the carrier's gravity (no route case). Ships' own flight samples are taken in their
parent frames and do not change.

### 5.2 The walker relocation and membership crossings

**Walker relocation** (`walk::relocate`, used by crossings, F5's body crossings for walkers and `Place`): one commit,
or nothing.
- **Position**: the feet carried link by link (F4 row 9).
- **Velocity**: the feet's point velocity carried (`v' = v_s + R v + Ω × R r`, F4's link algebra).
- **Facing**: the carried forward vector's frame-XY direction, `atan2` to µdeg (F8-12); a near-vertical forward vector
  (`|xy| < 10⁻⁶` of its length) keeps the old facing. `orientation` re-derived. **`angular ← 0`**: the frame's `Ω` is
  not carried into a walker's spin (walkers have none, Declared).
- **Support**: **cleared**, `grounded ← 0` (finding r4-15). A support's walkability is relative to the frame's +Z, so
  it is never carried across a frame change; the next tick's ground step (the airborne law, one tick's fall) finds and
  validates the support in the new frame — the feet, on the floor within micrometres, cross its plane within `τ`,
  measured relative to the support's motion over the tick (§4.6), so a support translating up or down is found as a
  static one is. A walker cannot jump on the tick after a relocation.
- **Membership**: `+1`, checked; with the carried velocity beyond ±2⁴⁰, a position outside the admitted range, a
  refused link, the depth limit or an exhausted epoch, the relocation is refused and nothing changes (a crossing is
  retried next tick).
- A relocation increments membership once; a tick can relocate a walker several times only through F5's body
  crossings (WP-F5 §2.5, each one increment) followed by at most one ship crossing below.

**Crossings** (stage 6, at most one ship crossing per tick, after F5's body crossings). Both tests are made on **one
capsule, the ship's capsule** (finding r3-13): the capsule upright **in the ship's frame** (axis the ship's +Z) standing
on the walker's feet carried into that frame. Its **axis segment** `A` runs from `feet_S + hc − h` to `feet_S + hc + h`
along the ship's +Z. Two predicates on `A` and the ship's `Grid` (finding r5-10):
- **`inside(S)`** — **axis containment**: `A` meets the **closed** `Grid` volume (some point of `A` lies inside it or
  on its boundary). This is what `contact::in_grid` tests (an axis segment, no radius), made exact (§9.3).
- **`dist(S)`** — the least distance from `A` to `S`'s `Grid` triangles.

The rules:
- **Exit.** A walker in a ship frame `S` (its ship's capsule is its own capsule) relocates to `S`'s parent when
  `not inside(S)` **and** `dist(S) > r`.
- **Entry.** Otherwise, for each ship `S` whose frame's parent is the walker's frame, in persistent-id order: after the
  locality test in the parent frame (a ship farther than its grid reach plus the capsule's extent on any axis is not
  entered, and its link is not used), the walker's feet carried down `S`'s link give `feet_S`; the walker relocates into
  `S` when `inside(S)`; the first such ship wins.
- **Hysteresis** (Declared): an axis outside the grid at a distance in `(0, r]` keeps whichever membership the walker
  has. Equality: `dist = r` keeps a walker inside; distance 0 (the axis touching the boundary) is `inside`. Both tests
  read the same feet point and the same axis, so the band is `r` (360 mm standing) whatever the ship's attitude, against
  a relocation error of micrometres (WP-F3 §6). On a rolled ship the walker's own capsule in the hangar frame differs
  from the ship's capsule, but it is never the one tested.
- **Tests**: stationary feet with `A` outside the grid at distances 0, `r/2`, `r` and `r + 1 s-unit`, from both starting
  memberships: at 0 a walker outside enters and one inside stays; at `r/2` and `r` neither changes; at `r + 1 s-unit`
  one inside exits and one outside stays; and a stationary walker at a grid face of a ship rolled 0°, 45° and 90° for
  3,600 ticks: no relocation after the first. With F5 and F6 (finding r6-9): a walker aboard a quantum-capable ship
  across its leg's arrival tick (frame and membership unchanged, walking continuous, no crossing); a walker entering a
  ship on the tick that ship arrives in the walker's frame (the post-arrival link); a walker whose own walk is
  `OutOfRange` (no crossing of any kind that tick, the vacuum sampled).
A walker in a content frame leaves it by position only through F5's body crossings.

### 5.3 Ship → hangar, and the walk out at Lorville

- **c2_hangar** (the traversal automation scenario: the C2 has the lift, the ladder, the doors and the seats the
  automation exercises): the C2's frame is a child of the hangar's content frame (`environment_frames`). Walking down
  the rear ramp the walker leaves the C2's grid and relocates to the hangar frame; walking back up it enters the C2's
  frame.
- **The route** (`phase1_route`): the route ship is the **Golem** (WP-F0: the C2 does not fly the trip; it serves
  the clearance tests and, here, the traversal automation). The walk-out is: the walker leaves the Golem's pilot seat
  (Part B's seat exit), walks out through the Golem's own geometry (its apertures, ladders or lifts as its `interior`
  section gives them), leaves the Golem's grid and relocates to the Lorville hangar frame, and stands on the hangar
  floor. PR 1's archive test prints the Golem's interior (grid, seats, ladders, lifts, apertures, sensors); PR 2 proves
  the path from the pilot seat's exit end to the hangar floor reachable on the Golem pack standing on the Lorville pad
  of the route bundle. If the Golem's exit needs a traversal F8 does not model (for example a ladder outside its grid),
  PR 1 reports it as a blocker to the coordinator before PR 2 starts; if it needs a ladder inside its grid, PR 2's
  reachability stops at the ladder's foot and Part B completes it.
- **Hangar → body is not on the route.** The hangar's grid is `WholeFrame` and the route has no city geometry (WP-F0
  decision 6). F8 reads WP-F0's "walk out" as out of the ship into the Lorville hangar (§13 Q1, pending; it affects
  only PR 4's route run).

### 5.4 Stale epochs (the command half, PR 2)

- **Commands.** `UC_WALK` is fenced by `(frame, membership)` in its header and `pose_epoch` in its payload: after any
  relocation (crossing, `Place`), a command naming the old epoch is a terminal `STALE`. The input latched before a
  crossing keeps its body-relative move for its hold; its absolute facing stops applying at the crossing (§4.2).
  `UC_DOOR_ORDER` and `UC_LIFT_CALL` are fenced by the ship's generation (§7.3).
- **The measure, Part A's half** (finding r6-12), taken **at command execution, in log order**: immediately before each
  `UC_WALK` executes — after the commands before it in the log — its header's generation, frame and membership and its
  payload's pose epoch are compared with the walker's state at that moment; a stale-epoch application is an `APPLIED`
  receipt for a command that did not match. Comparing with the completed tick's walker would count valid applications
  as stale: an input applied at stage 1 on a tick whose stage 6 crosses, and a `Place`, which advances the membership
  itself. Over PR 2's crossing tests and corpus the count is zero. Pinned: an applied `Place` followed in the same tick
  by a command with the old fence (`STALE`, not counted against the `Place`), and an applied input on an autonomous
  crossing tick (valid). Part B adds the sample half (no sample applied by an observer after
  one of a newer epoch) and runs both through the live path (§16 B3, B5).

## 6. Doors and lifts (PR 2)

### 6.1 Commands, not grants

Mapped doors and lifts are canonical ship state driven by **session commands** — `UC_DOOR_ORDER` (an order for an
aperture) and `UC_LIFT_CALL` (a stop requested) — by the rules' sensors and by the lift; they use **no registrar
resource** (finding r4-4: in one session nothing else contends for them; N5b's door and lift sharing between clients is
Phase 2's, §18). Every timing and geometry decision — sensors, an occupied doorway on a close, every door clip's
timing, the lift's queue, doors, ground contact and departure — is the rules'. Unbound sessions accept both commands
from their caller; when and why the game sends them (the use key, Ship Link, the access policy, the cargo job) is Part
B's (§16 B5).

### 6.2 Apertures (doors)

- **Row**, per ship incarnation and aperture, in this order: `locked u8`, `target u8` (the commanded endpoint: a free
  aperture's last `UC_DOOR_ORDER`; a lift-bound aperture's lift command), `demand u8` (a sensor window is open),
  `sensor_last u64`, `sensor_delay u32` (the window: demand open while `k − sensor_last ≤ sensor_delay`), `effective u8`,
  `since u64`, `settled u8`, `deferred u8`. The **initial row**: `target` = `effective` = the pack's `initial_open`
  (absent: closed), unlocked, `demand = 0`, `sensor_last = 0`, `sensor_delay = 0`, `since = 0`, `settled = 1` (finding
  r4-10: the authored endpoint is in force from tick 0), not deferred.
- **Lift-bound apertures** — a lift's gates, landing doors and gateways (§3.2) — take their target only from their lift
  (finding r5-6): `UC_DOOR_ORDER` on one is `DENIED`, sensors bound to one are ignored, and `locked` stays 0. An
  initially open lift gate starts with its lift target open, and the lift closes it by setting the target.
- **`UC_DOOR_ORDER`** (24, §7.3), at stage 1: `target` and `locked` set by the action (open, close, lock, unlock,
  close-and-lock, open-and-unlock).
- **Effective target**: for a lift-bound aperture, `target`; for a free one, open when `target` is open, or when
  `demand` is set and the aperture is not `locked`; else closed. It is a function of the row, **re-evaluated at the
  moment any of its inputs changes**: at stage 1 (an order), at stage 4 (the lift sets a target, inside its settling,
  before its departure check reads the aperture, §6.3) and at stage 6 (a sensor window opens or ends).
- **A change of the effective target** at tick `k`:
  - **to closed**: `since ← k`, `settled ← 0`, and occupancy is checked at once (finding r4-10): if any walker's capsule
    meets the aperture's closed triangles at that moment (stage 1: walkers as the commands before it in log order left them, a `Place` or create included; stage 4: as stage 1 left them;
    stage 6: at this tick's end), `deferred ← 1` and the collision stays open. The deferral is re-checked at every
    stage 6; when clear, `deferred ← 0`, `since ← k` (the closing clip starts timing only now), and the closed
    collision applies from tick `k + 1`. No walker ever
    steps against a closed endpoint decided while it stood in the doorway;
  - **to open**: if `deferred` (a close whose collision never closed), `deferred ← 0` and `settled ← 1` with `since`
    unchanged — the collision never left open, so no opening clip blocks; otherwise `since ← k`, `settled ← 0`.
- **Collision at tick `k`** (as read by the departure check at stage 4 and by walkers at stage 5): open triangles when
  `deferred`, or when `effective` is open and (`settled` or `k − since ≥ open_ticks`); closed otherwise. At stage 6,
  `settled ← 1` once `k − since ≥ max(open_ticks, close_ticks)` and the row is not deferred. So an opening door blocks until its clip ends, and a
  closing door blocks at once unless deferred (Declared). Times compare elapsed ticks, never a sum (§6.4).
- **Occupancy**: a walker's capsule meets the closed triangles when, after locality (§4.4), some closed triangle is
  within `r` of its axis segment (exact in the band, §9.3).
- **Sensors**, at stage 6, in this order: (1) every free aperture with `demand = 1` and `k − sensor_last >
  sensor_delay` ends its window (`demand ← 0`, `sensor_last ← 0`, `sensor_delay ← 0`); (2) a sensor is occupied when
  a walker whose contact set includes the ship (§4.4's relation), past the sensor-reach locality test, has a capsule
  whose AABB in the ship's frame meets the box (exact `i128`, per axis); for each occupied sensor with exit delay `d` and each
  free aperture it opens, the window is replaced when `demand = 0` or `d ≥ sensor_delay − (k − sensor_last)` (the new
  window ends no earlier; the subtraction is safe because (1) left `k − sensor_last ≤ sensor_delay`): `sensor_last ← k`,
  `sensor_delay ← d`, `demand ← 1`; (3) the effective targets that changed are re-evaluated. So an aperture's demand
  stays open through `d` ticks after the last occupied tick of the sensor whose window ends last.
- **Capacity**: every aperture of every live ship has its row reserved at `Create` (§2.4).
- Content-frame apertures (hangar doors) stay at their initial state (Declared). Ships' hull contact is unchanged.
- **Restore** checks per row: the initial-row omission (§2.4); `since ≤ K`; **the clip-age invariant only while a clip
  is timing** (finding r6-3): `settled = 0` and `deferred = 0` ⇒ `K − since < max(open_ticks, close_ticks)` — a deferred
  row has no clip running and may be any age (a walker held in a gate for longer than both clips, or two zero-duration
  clips deferred on their first tick); `effective` equal to the row's function; `deferred = 1` ⇒ `effective` closed and
  `settled = 0`;
  `demand = 1` ⇒ `sensor_last ≤ K`, `K − sensor_last ≤ sensor_delay` and `sensor_delay` equal to the exit delay of a
  sensor bound to the aperture; `demand = 0` ⇒ `sensor_last = sensor_delay = 0`; a lift-bound aperture has `demand = 0`
  and `locked = 0`.

### 6.3 Lifts: the rules run the lift

The rules own the lift's queue, doors, ground contact, departure and motion, from data and intents, following WP-P5's
reading of the game's logic (Read). There is no lift grant (one session; finding r4-1): a call is the session caller's
command. WP-P5's working behaviour is kept: the cold first press at the hold opens the doors; the ground stop rests on
the first surface below it.

- **Row**, per ship incarnation and lift, in this order: `phase u32` (0 Idle, 1 Closing, 2 Gateway, 3 Moving,
  4 Opening, 5 Dwell), `at u32`, `at_offset i64` (the carriage's offset from the rest stop along the axis, s-units),
  `dest u32` (the **committed destination**, valid from Closing to the end of Moving; finding r4-11), `to_offset i64`,
  `start u64` and `n u32` (the current timed phase began at `start` and lasts `n` ticks: Closing `max(close_ticks)`,
  Gateway `max(open_ticks)`, Moving the plan's `N`, Opening `max(open_ticks)`, Dwell `OpenWaitTime`; finding r5-12),
  `blocked u8`, `dir i8` (the last leg's direction), `queue [u8; 5]` (stop + 1, or 0), `disp i64` (the carriage's
  signed displacement at the last completed tick, s-units; finding r7-6). The **initial row**: Idle at the rest stop,
  its offset, `start = n = 0`, nothing queued, `dir = 0`, `disp = 0`; its apertures at their initial rows.
- **`UC_LIFT_CALL`** (25, §7.3): applied (queued) when the stop exists and the queue has room or already holds it;
  otherwise `DENIED`.
- **Setting an aperture**: "the lift sets `a` open (closed)" writes `a`'s `target` and re-evaluates it at once (§6.2),
  with the occupancy deferral against walkers as stage 1 left them; the departure check below reads the result.
- **The phase machine**, run each tick at stage 4 (§4.1), in lift order. A timed phase **ends** when `k − start ≥ n`.
  The machine **settles**: it repeats the steps below until the phase is timed and not ended, is `blocked`, or is Idle
  with an empty queue, so zero-duration doors and a zero dwell pass within the tick, and no stored unblocked phase has
  ended. **Bound** (finding r6-11): the queue never grows during stage 4 (calls arrive only at stage 1), and one
  queued stop's cycle is at most six steps (Idle's choice, Closing ended, Gateway ended, the departure check with a
  zero-travel arrival, Opening ended, Dwell ended), as is finishing the phase in progress at the tick's start; so a lift
  settles in at most `6 · (q + 1) ≤ 36` steps, `q ≤ 5` the stops queued at stage 4's start. The loop is bounded by that
  count, which is never reached early by a legal state (the tests reach it: five queued stops with zero-duration doors
  and dwell and a zero-travel ground contact at each departure).
  1. **Idle**, queue non-empty: choose the queued stop nearest to `at` in the last direction, else the nearest (ties:
     lower index) (Read: WP-P5 §5 step 1); remove it. If it is `at`: **open** (below). Else `dest ← it`, Closing: the
     lift sets the gate and `at`'s landing doors closed; `(start, n) ← (k, max(close_ticks))`.
  2. **Closing** ended: if the leg to `dest` passes gateway apertures, the lift sets them open, Gateway with
     `(start, n) ← (k, max(open_ticks))`; else the departure check.
  3. **Gateway** ended: the departure check.
  4. **Departure check** for `dest` (also re-run at each tick's stage 4 while `blocked`), on the apertures as §6.2 gives
     them now, after the targets set this tick:
     - **every gate and `at` landing door has finished closing** (finding r7-7): its effective target closed, not
       deferred, and `k − since ≥ close_ticks` — its **own** clip, timed from when that door actually began closing,
       which after a deferral is the tick the deferral cleared, not the lift's Closing timer (P5 waits for both clips,
       WP-P5 §5 step 2). After a long deferral cleared at `K`, a door with a 60-tick clip releases the lift at
       `K + 60`, not `K + 1`;
     - every gateway of the leg has open collision (its opening clip finished, §6.2);
     - **no other door obstructs the shaft** (finding r7-11; `SweepLiftLeg`, `SCVehicleLifts.cpp:452`, Read): for every
       aperture of the ship that is not lift-bound (to any lift), whose `origin` (§3.2) lies in the leg's path box — the
       union of the carriage's AABB at `at_offset` and at `dest`'s authored offset — and not inside the carriage's AABB
       where it stands, the aperture must have **open collision** with its opening clip finished; closed or still
       moving, the departure waits (P5 blocks a closed one and waits for a playing one; F8 re-checks either way). Exact
       `i128` box tests on integer points;
     - no walker's capsule other than a rider grounded on the carriage meets the carriage's swept AABB over the leg
       (exact `i128` AABBs, per axis).
     Then the **ground contact**: for a downward leg the carriage's integer AABB is
     swept along the axis from `at_offset` toward `dest`'s offset against the ship's parent frame's geometry (Deck and
     Hull; not this ship's own; after locality; triangles the box already overlaps and hits not opposing the motion
     ignored; P5's rule) with `contact::box_cast`; the first hit sets `to_offset` to the contact less the 1 mm skin
     (F8-17), else `dest`'s own offset. Clear and `to_offset ≠ at_offset`: Moving, `(start, n) ← (k, N)` for
     `L = |to_offset − at_offset|`, `blocked ← 0`. Clear and `to_offset = at_offset` (**zero travel**, a contact within
     the skin): arrival at once (step 5). Not clear: the phase stays, `blocked ← 1`. A gate whose close was deferred
     keeps open collision, so a walker standing in the gate holds departure until it leaves.
  5. **Moving** ended, and zero travel: `at ← dest`, `at_offset ← to_offset`; the lift sets the gateways whose
     `Arrived at` link names `dest` closed; **open**.
  6. **Opening** ended: Dwell, `(start, n) ← (k, OpenWaitTime)`.
  7. **Dwell** ended: Idle, `start = n = 0`. A call for `at` during Opening or Dwell is merged: Dwell restarts
     (`start ← k`).
  **Open** (one operation for a current-stop call and an arrival; finding r4-1): the lift sets the gate and `at`'s
  landing doors open; Opening with `(start, n) ← (k, max(open_ticks))`. A new call never changes `dest` once committed.
- **The leg plan** (Declared discrete form of WP-P5's Read trapezoid, `a = v² ÷ (2E)`), for `L ≥ 1`:
  `n_r = min(⌈120 E ÷ v⌉, ⌈√(2 E L) ÷ v⌉)`, `n_c = max(0, ⌈L ÷ (60 v)⌉ − n_r)`, `D = n_r + n_c`, `N = 2 n_r + n_c`
  (`≤ 2²⁰`, admission); the offset after `j = k − start` ticks `s(j) = ⌊L j² ÷ (2 n_r D)⌋` for `j ≤ n_r`,
  `⌊L (2j − n_r) ÷ (2D)⌋` for `n_r ≤ j ≤ n_r + n_c`, `L − ⌈L (N − j)² ÷ (2 n_r D)⌉` for `j ≥ n_r + n_c`, `L` for
  `j ≥ N` (F8-13); the carriage is at `at_offset ± s(j)`. `s(0) = 0`, `s(N) = L`, non-decreasing; per-tick
  displacement ≤ `⌈L ÷ D⌉ ≤ 60 v`. C2: hold → top **N = 298**; ground → top **N = 418**; hold → the `c2_hangar` pad's
  contact (5.966 m) **N = 268** (WP-P5 measured 4.46 s).
- **The carriage's offset and its stored displacement** (findings r6-11, r7-6). The row's **offset at a tick** is
  `at_offset ± s(k − start)` in Moving and `at_offset` in every other phase. The carriage's **displacement at tick
  `k`** is the signed difference along the axis between the offset the row gives **after** stage 4's settling and the
  offset the row gave **before** it (the row as tick `k − 1` left it). So the departure tick moves 0 (`s(0) = 0`), a
  descent is negative, and the arrival tick — whose settling replaces Moving by Opening, or by a later phase when the
  doors and dwell take zero ticks, before walkers read it — still moves its final `±(L − s(N − 1))`; a zero-travel
  arrival moves 0. The rider's support transport (§4.6) uses the two offsets themselves. Because settling overwrites
  the Moving row, the displacement **is stored in the row** (`disp`, below) and published from it as
  `UcLiftState.vel`, so a restored arrival tick publishes the same value as the live one.
- **Geometry.** The carriage's objects, authored at the rest stop, are translated by the carriage's offset (exact).
  Riders are carried by their support transport (§4.3, §4.6). The carriage never pushes a walker (the departure check
  keeps its path clear; one that walks in later is in the overlap set). Its own grid is not used (Declared). At the
  ground contact the rider leaves the C2's grid and relocates to the hangar frame; stepping off onto the pad drops it
  about 21 cm, within the leg gap.
- `QueueWaitTime` and `IdlingPeriod` are carried and unused: there is no batching wait and no idle return (Declared,
  §12).
- **Restore** checks: `phase` in 0–5; `start ≤ K`; Closing and Gateway with `dest` set and (`K − start < n` or
  `blocked`), `n` equal to the phase's duration from data; Moving with `K − start < n`, `n` equal to the plan's
  recomputation and `blocked = 0`; Opening and Dwell with `K − start < n` and `n` from data; Idle with `start = n = 0`;
  distinct queued stops; offsets within the admitted travel; the lift's apertures' targets consistent with the phase
  (gate and `at` landing doors closed from Closing to the end of Moving; the leg's gateways open in Gateway and Moving);
  **`disp`** (finding r7-6): in Moving, exactly `±(s(j) − s(j − 1))` with `j = K − start` (0 at `j = 0`), signed by the
  leg; in every other phase either 0 or — the arrival tick, whose zero-duration doors and dwell may have settled the
  row into any later phase — a value whose sign is the last leg's (`dir`) and whose magnitude is at most that leg's
  largest per-tick step `⌈L ÷ D⌉` (`L ≤` the lift's travel, so `|disp| < 2⁵⁴`).

### 6.4 Timers, never sums (finding r5-12)

Every timed state of Part A stores the tick it began and its duration, and tests elapsed ticks: input latches
(`latched_at`, `hold_ticks`; live while `k − latched_at < hold_ticks`), sensor windows (`sensor_last`, `sensor_delay`),
aperture clips (`since` with the aperture's clip ticks) and lift phases (`start`, `n`). `start ≤ k` is an invariant
(set to the current tick; restore checks it), so `k − start` never underflows, and **no deadline is ever formed as a
sum**, so none overflows. F1's tick counter is the only exhaustion: the host refuses the step after tick `u64::MAX`
(`host.rs:291`), and every state a completed tick leaves restores, including a lift whose plan would end beyond
`u64::MAX`. Published timers are published as start and duration (§7.4). Part B follows the same rule for its timers
(remount, transitions, §15.2).

## 7. Commands and publication (ABI v3.4, PR 2)

Record versions stay 3; every new record and array follows F1's extension rule; no existing record, array or call
changes its layout or meaning for existing callers. F8 emits no new `UcEvent` codes (72 onward stay free) and no tagged
receipt results.

**Capabilities**:
- `UC_CAP_WALK` = 65,536, **advertised by PR 2**: the walker kind, `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`, the
  sensors and the lift phase machine, `UcWalker` (Part B's bytes zero), `UcLiftState`, `UcAperture`, `UcStatus`,
  `UcBuffers` and `UcPublication` v3.4.
- `UC_CAP_WALK_GRANTS` = 131,072, **reserved** for Part B (PR 3); PR 2 never advertises it.

### 7.1 `UC_CREATE` for a walker

Kind 3 (`UC_KIND_WALKER`), content = actor ordinal, frame, the feet (mm), velocity (mm/s; each axis within ±2⁴⁰
v-units after conversion, else `DENIED`), orientation (a yaw quaternion, else `DENIED`). In a bound session the
requested id must be `UcConfig.actor` (`UC_BAD_COMMAND`). The walker starts Walking, Stand, `pose_epoch` 1, airborne.
`UC_CREATE` of a ship is `DENIED` when it would exceed the reserved aperture or lift totals (§2.4).

### 7.2 `UC_WALK` (22)

Header: the walker incarnation (its subject and lane) and its fence (`frame`, `frame_epoch` = membership), as
`UC_THRUST`. A bound session requires the walker to be `UcConfig.actor`'s.

| Payload field | Type (offset) | Range |
|---|---|---|
| `pose_epoch` | `u64` (0) | ≥ 1 |
| `move_ppm[2]` | `i32` (8) | forward, right; each in `[−10⁶, 10⁶]` |
| `facing` | `u32` (16) | µdeg, `< 360,000,000` |
| `gait` | `u32` (20) | 0–5 |
| `jump_seq` | `u32` (24) | any |
| `crouch` | `u32` (28) | 0, 1 |
| `hold_ticks` | `u32` (32) | 1–60 |
| `action` | `u32` (36) | 0 none, 1 `MountLadder` (Part B; `DENIED` in PR 2), 2 `Place` |
| `action_ref` | `u32` (40) | MountLadder: ladder ordinal; Place: target frame |
| `action_end` | `u32` (44) | MountLadder: 0 bottom, 1 top; otherwise 0 |
| `place_mm[3]` | `i64` (48) | Place: the feet in the target frame, each within F4's admitted millimetre; otherwise 0 |
| — | (72–95) | zero |

- Out-of-range values or nonzero reserved bytes are `UC_BAD_COMMAND` at admission.
- Executed in log order: a fence or `pose_epoch` that does not match is `STALE`; an action the mode does not allow
  (§2.3) or that is refused (§4.10) makes the command `DENIED` (result 0) with nothing latched; otherwise the input is
  latched (`latched_at ← tick`), the action executed once, `APPLIED`.
- 60 ticks bound how long a lost client's input moves its walker.

### 7.3 `UC_DOOR_ORDER` and `UC_LIFT_CALL` (finding r5-1)

| Kind | Subject and lane (header) | Payload |
|---|---|---|
| 23 | — | reserved for `UC_SEATING` (Part B); refused at admission (`UC_BAD_COMMAND`) until PR 3 |
| `UC_DOOR_ORDER` (24) | the ship incarnation: `entity` (also the lane), `generation`; `frame` and `frame_epoch` zero | `actor u64` (0), `aperture u32` (8), `action u32` (12: 1 open, 2 close, 3 lock, 4 unlock, 5 close-and-lock, 6 open-and-unlock) |
| `UC_LIFT_CALL` (25) | the ship incarnation, as above | `actor u64` (0), `lift u32` (8), `stop u32` (12) |

- **One subject.** The header names the ship, which is also the duplicate lane (WP-F1 §2: the lane is the header's
  `entity`), exactly as `UC_DEMAND` (WP-F4 §3). The acting actor rides in the payload: `actor ≠ 0` at admission, and a
  bound session requires `actor = UcConfig.actor` (`trusted_ok`, as `UC_DEMAND`'s pilot), else `UC_BAD_COMMAND`. The
  actor's walker need not exist or be aboard (an order from Ship Link while seated, or with no walker in the session).
  Every other byte zero; `frame`, `frame_epoch` nonzero is `UC_BAD_COMMAND`.
- **Names.** Command 24 is `UC_DOOR_ORDER` and 25 `UC_LIFT_CALL`; the registrar's resource constants `UC_DOOR` = 2 and
  `UC_LIFT` = 8 keep their meaning.
- **Execution**: F1's lookup and fence first — a ship never created is `DENIED`; a generation that is no longer current
  (the ship destroyed, or re-created since) is `STALE`; then the aperture (lift, stop) ordinal must exist, an aperture
  must not be lift-bound and the queue must accept the call, else `DENIED`; otherwise `APPLIED`. Result 0.
- **Lanes and recovery: the guarantee the caller gets** (finding r6-13). Commands on one ship's lane share its
  increasing `source_seq` and `request_id` (F1), whatever their kind (`UC_DEMAND` included). Receipts correlate by
  `(ship, request_id)`.
  - **Exact outcome**: F1's guarantee (WP-F1 §3, "Resync and recovery"): `uc_lane_receipt(ship)` returns the original
    terminal receipt **only while the order is the lane's latest command**, so a caller that needs a lost order's
    outcome keeps **one outstanding request on that ship's lane** (no demand or other order behind it) until it has the
    receipt. F8 retains no other request outcomes.
  - **Reconciliation, not history**: otherwise the caller reconciles with **current state** from the publication
    (`UcAperture`'s `target` and `locked`, `UcLiftState`'s queue and `dest`): it learns whether the state it wants holds
    now, not what happened to a superseded order — an open door may reflect that order, a later one or a target that was
    already open; a call may already have been served and left the queue. The game (Part B, B5) re-sends an order whose
    wanted state does not hold.
  - A delayed order whose target tick falls after the ship's re-creation is `STALE` and leaves the new incarnation's
    rows untouched.
- **Tests**: a bound actor (id `A`) ordering a door and calling a lift of a ship of a different id `S`: both receipts on
  lane `S`; a lost receipt recovered exactly by the lane receipt with one request outstanding; **two histories with the
  same final publication and different original receipts** (an open order `X` naming the current incarnation,
  `APPLIED`, against the same `X` naming the previous incarnation, `STALE`; each followed by the same open order `Y`;
  and an open `X` against a close `X`, each followed by `Y`): the lane receipt is `Y`'s in both, the publication identical, and reconciliation reaches the
  same wanted state; an order accepted for a later tick with the ship destroyed and re-created in between: `STALE`, the new
  incarnation's rows initial; `actor ≠ UcConfig.actor` in a bound session and `actor = 0` anywhere: `UC_BAD_COMMAND`;
  a lift-bound aperture ordered: `DENIED`; kind 23: `UC_BAD_COMMAND` under PR 2.

### 7.4 Publication

- Walkers appear in entity views and `UcMotion` like any entity (feet, velocity, orientation).
- **`UcWalker`** (176 bytes, entity id order): `size u32` (0), `version u32` (4), `entity u64` (8), `generation u64`
  (16), `mode u32` (24), `stance u32` (28), `facing u32` (32), `grounded u32` (36), `pose_epoch u64` (40),
  `discontinuity u64` (48), `transition_seq u64` (56), `jump_seq u32` (64), then **bytes 68–175 reserved for Part B**
  (intended: the ladder and its height, the seat incarnation — its generation `u64` on the wire, WP-F1 §3 — and pose, the transition descriptor), zero under
  `UC_CAP_WALK` alone. Part B fixes their meaning within these bytes, without changing the size or bytes 0–67; a caller
  reads them only when `UC_CAP_WALK_GRANTS` is advertised.
- **`UcLiftState`** (80 bytes, ship then lift order; generations `u64` on the wire as WP-F1 §3 specifies, widened
  from the canonical `u32`; finding r7-14): `size`, `version` (0, 4), `ship u64` (8), `generation u64` (16), `lift
  u32` (24), `phase u32` (28), `at u32` (32), `dest u32` (36), `blocked u32` (40), `duration u32` (44, the row's `n`),
  `start u64` (48), `offset i64` (56, s-units from the rest stop along the axis, in the ship's frame), `vel i64` (64,
  v-units = s-units per tick, the ship's frame: the row's stored `disp`, §6.3), `queue u8[5]` (72), reserved (77–79).
  Every lift of every live ship (≤ 4,096).
- **`UcAperture`** (48 bytes, ship then aperture order; `generation u64`): `size`, `version` (0, 4), `ship u64` (8),
  `generation u64` (16), `aperture u32` (24), `collision_open u8` (28), `effective_open u8` (29), `target_open u8`
  (30), `locked u8` (31), `deferred u8` (32), `demand u8` (33), `settled u8` (34), `lift_bound u8` (35), reserved `u32`
  (36), `since u64` (40). Exactly the rows that differ from their initial row (§2.4's rule; ≤ 65,536). Unreal presents
  mapped doors from it. `collision_open` is the collision the row gives at the published tick after stage 6 (what
  walkers of the next tick read until stage 1 changes it).
- **Every published field is stored state or a pure function of it** (round 7's sweep): `UcLiftState.vel` is the stored
  `disp`, never recomputed from a row settling has overwritten; `start`, `duration`, `phase`, `at`, `dest` describe the
  settled row; `UcAperture`'s fields are the row's; `UcWalker`'s are the walker part's. Layout asserts in Rust and C
  for every record and stride (F1's `size`/`version` rule).
- `UcStatus` v3.4 (104 bytes) appends `walk_carry_refusals`, `walk_overlaps`, `walk_blocked` and `registrar_skips`
  (`u64` each; `registrar_skips` is Part B's and zero in PR 2).
- `UcBuffers` v3.4 (184 bytes: F6's 136 plus three pointer, capacity and stride triples) and `UcPublication` v3.4
  (152 bytes: `walker_count`, `lift_count`, `aperture_count`, reserved). The three arrays are covered together; mixed
  coverage is `UC_INVALID`. Layout asserts in Rust and C.
- `UcWalkSample` and its read call are Part B's (§16 B3); no Part A record or call depends on them.

## 8. The prepared start (PR 2)

Findings r4-16, r7-2. **The seat belongs to the scenario's primary vehicle**, not to a placement: `c2_hangar` has a
top-level `vehicle` and no placements (F10's placements require a world and a landing area), so a placement index
cannot name the C2. The definition's `player` object gains `start_seat`: the `Seat` pose id of the **primary vehicle**
— the definition's `vehicle`, which is `vehicles[0]` of the prepared record (`UCScenario.cpp`'s vehicle list) and, in a
scenario with placements, the pilot placement's vehicle (F10 requires exactly one pilot, whose vehicle is the
scenario's). `c2_hangar`: `"player": {"camera": "first", "start_seat": "<the C2 pilot seat's pose id>"}`;
`phase1_route`: the Golem's (§5.3). The walker starts standing at that seat's exit end at the attachment's initial state
(§3.2). (The hangar-waypoint alternative is dropped: its labels come from scene-manifest entities, panels and inventory
records that no pack carries.)

Prep runs `scviewer scenario-start` (new, archive-free): it takes the exit end from the primary vehicle's `interior`
section, grounds it with §4.6's probe under the grounded law at the end (`f₀ = f₁` = the end: a support up to a leg gap
above or below it) **against that vehicle's own section** (the ship frame's member 1, which needs no placement of the
ship), **rounds the feet to `UC_CREATE`'s millimetre** (up in z, so it never sinks), checks the standing capsule at
that millimetre pose clear in the same section (§4.5's start contact, no penetrated or touching triangle), and writes
`player_start` (`vehicle_index` 0, the seat's pose id, feet in mm in the ship frame, facing in µdeg) into the prepared
record. The game's record check, the deep check and `scenario-verify` require it exactly when the definition has
`start_seat`, with `vehicle_index` 0, and the deep check re-derives it. A seat whose exit end is blocked or has no floor
within the span refuses prep; a `start_seat` that names no `Seat` pose of the primary vehicle is refused at source load.

**Resolution to the spawned incarnation** is PR 4's (Part B, B5; it needs F9's placed identities): the walker is created
in the ship frame of the primary vehicle's incarnation — in `c2_hangar` the one ship the scenario spawns, in
`phase1_route` the pilot placement's ship — tested on both.

## 9. Determinism and arithmetic

### 9.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F8-1 | DataCore `f32` → µm, µm/s, ppm, µdeg; clip durations → ticks | prep | half away from the exact value; durations up | §3.4 |
| F8-2 | walkability: `c_a = libm::cos(maxClimbAngle)` in binary64; `n · z ≥ c_a |n| |z|` | session creation, per query through rotated links | the cosine binary64; the comparison exact in `I512` (§9.3) | operands `< 2³⁸⁸` (§9.3) |
| F8-3 | facing → `(cos ψ, sin ψ)` ppm; yaw quaternion `(0, 0, sin ψ/2, cos ψ/2) · 2³⁰` | per facing change | half away; F4 row 8's canonical sign | unit scale |
| F8-4 | direction normalisation; `v_des` | stage 3 | `isqrt` up; truncate | `|v_des| ≤ s (1 + 10⁻⁶) ≤ 6,000,006,000 < 2³³` (§4.2) |
| F8-5 | inertia step `(v_des − u) · k_i ÷ (6 · 10⁷)` | stage 3, grounded | half away | `|v_des − u| ≤ 2⁴¹`, `k_i ≤ 6 · 10⁷`: product < 2⁶⁸ |
| F8-6 | `v_j = 60 · ⌊√(2 |g_z| h)⌋` | at a jump | floor | `|g_z| ≤ 2³¹`, `h ≤ 2²¹` µm: radicand < 2⁵³, `v_j < 2³³` |
| F8-7 | a point, displacement or direction carried across a link for a query; a support's point velocity | per query | F4 row 9 | F4's link bounds; refusal: no move (§4.4) |
| F8-8 | hit normal → ppm | per hit | half away | unit scale |
| F8-9 | a sweep's move `⌊t' · d_i⌋` | stage 3 | toward zero | `|move| ≤ |d_i| ≤ 2⁴¹` |
| F8-10 | slide `x − n (x · n) ÷ 10¹²` | stage 3 | half away | `|x| ≤ 2⁴¹`: products < 2⁸² |
| F8-11 | the feet at the support height `z* = max(bottom, min(c_z, z_p))` | stage 3 | `c_z` and `z_p` each to the nearest s-unit, half away | within the probe span and `c_z ≤ top + r_g`: `≤ 2g + 1 mm + |f₁_z − f_s_z| + r_g` |
| F8-12 | facing re-projection `atan2` → µdeg | at a relocation | half away, mod 360° | — |
| F8-13 | lift offset `s(j)` | per lift per tick | floor (rising pieces), ceiling in the subtracted falling piece | `L < 2⁵⁴`, `j ≤ 2²⁰`: products < 2⁹⁵ |
| F8-14 | reserved (Part B: ladder rates) | | | |
| F8-15 | reserved (Part B: transitions) | | | |
| F8-16 | reserved (Part B: samples) | | | |
| F8-17 | the lift's ground contact: the carriage box cast's fraction → `to_offset` | at a downward departure | toward the start, then the 1 mm skin | within the leg |
| F8-18 | reserved (Part B: ladder dismount composition) | | | |
| F8-19 | the certified entry in the uncertain band | per near-tangent cylinder or sphere | the largest `j · 2⁻⁴⁰` below the exact entry | `t ∈ [0, 1)` |

### 9.2 Bounds and overflow policy

Every operand is bounded by admission (§3.4), by state invariants, or by saturation, and no product leaves `i128`
(`I512` where §9.3 says so, with each width proved there):
- **Walker velocity and support velocity**: saturating at ±2⁴⁰ v-units per axis at every update (§4.3); `Create`
  denies, restore refuses and a relocation is refused beyond it (§5.2). A long fall reaches the bound and stays (a
  numeric terminal speed, Declared; no drag in the data).
- **Positions**: F4's admitted range, saturating in motion, checked at `Create`, `Place`, relocation and restore.
- **Per-tick quantities**:

  | Quantity per tick | Bound | From |
  |---|---|---|
  | motor displacement `d = vel` | `≤ 2⁴⁰` per axis | velocity saturation |
  | collide-and-slide moves | `≤ |d|` | F8-9 |
  | vertical adjustment of the feet | `≤ 2g + 1 mm + |f₁_z − f_s_z| (`f_s` the reference start, §4.6) + r_g < 6.26 m + 2⁴¹` | §4.6, leg gap ≤ 2 m, `r_g ≤ 1 m` |
  | undone step-up (feet back to `f₀`) | `≤ |d|` | §4.6 |
  | carriage step | `≤ 60 v ≤ 6 · 10⁹` | §6.3 |
  | support transport (its stored `support_vel`) | `≤ 2⁴⁰` per axis, else the move is refused | §4.6 |
  | relocation velocity | `≤ 2⁴⁰` per axis, else refused | §5.2 |
  | feet change in one tick, all causes | `< 2⁴³` s-units per axis | the sum above |

  So every state the motor writes passes restore's checks, autonomous changes (sensors, lift phases, crossings, ground
  contact) included.
- **Locality before narrowing** (finding r5-9): every query's per-member test is exact `i128` with operands below 2⁵⁴
  s-units after the query's extent is added to positions of up to 2⁸⁵ (no product is formed before it); every
  subtraction narrowed to `i64` or binary64 happens only after it (§4.4). Every squared distance F8 forms (the touching
  class, grid distance, occupancy) has both operands within one member that passed.
- **Timers**: elapsed comparisons only (§6.4).
- **Divisors**, each with an admitted or structural lower bound: the closest approach's `e · e` (a ray with no motion
  across the axis has none: no hit unless already in contact, decided by the start contact); `6 · 10⁷` and `10¹²`
  (constants); `⌈√(f² + r²)⌉` only when `f² + r² > 10¹²`; the lift's `v ≥ 1`, `E ≥ 1`, `n_r ≥ 1`, `D ≥ 1` (§6.3,
  `L ≥ 1 mm` from strictly monotone stops); the skin's `|d_i| > 0` (a zero displacement is not swept, §4.5); clip
  durations' frame rate and `DoorAnimationSpeed` > 0 (the writer refuses them); face normals' `|n| > 0` (degenerate
  triangles dropped); `z_p`'s `n · z > 0` (a walkable support).
- **Gravity**: F5's ≤ 2³¹ µm/s² after rotation.
- **Tests** at every bound, on both targets: speeds at 10⁸ µm/s with scale 10⁶, `inertia` at 0, 30/s and 60/s, a
  walker at ±2⁴⁰ v-units in a corner, positions at F4's admitted extremes (its own environment near the origin, §10),
  the longest admitted lift leg (`N = 2²⁰`), the 2 m jump at 2³¹ µm/s², and refusals one unit beyond each bound.

### 9.3 Floating point and exact fallbacks

Everything that enters state is exact integer, F4's quantised arithmetic, or these `f64` paths, each quantised once:
the narrow phase and distances (binary64 from rebased integers; `libm::sqrt`); `cos`/`sin` of the facing, the climb
angle's cosine and `atan2`. The canonical build's no-FMA contract covers them. **Every binary64 decision with a
boundary a test pins has an exact fallback** (round 5's sweep), and **every exact comparison has a proved operand
width** (finding r6-5 and its sweep).

**The exact arithmetic.** One fixed-width signed 512-bit integer type (`I512`, on the stack, no heap) for every exact
predicate below except those marked `i128`. The operands are bounded by admission and locality (§3.4, §4.4), each
after scaling to integers:
- pack vertices are `i32` millimetres, so edge vectors `|a_i| < 2³²` mm and integer normals `|n_i| < 2⁶⁵` mm²;
- every point a query uses (vertices, the start, the feet, segment ends) is rebased within one member that passed
  locality: `< 2³³` mm, `< 2⁵⁵` s-units per axis; displacements, probe spans and per-tick feet changes `< 2⁴⁴` s-units;
- carried directions (the capsule axis, the up axis) are ppm vectors, `< 2²⁰`; scaling by 10⁶ clears them (`+20` bits
  per factor); `r`, `h`, `g`, `τ`, `r_g` `< 2³³` s-units (`r + 10⁻⁹` mm cleared by 2,500: `+12` bits);
- `c_a = C · 2⁻ᵉ` with `C < 2⁵³`, `e ≤ 107` (`libm::cos` of an angle in `[0, 90°]`); the certified grid `2⁻⁴⁰`.

| Decision | Binary64 path | Exact fallback | Proved width (largest operand) |
|---|---|---|---|
| walkability (F8-2) | — | always: `n · z ≥ 0` and `(n · z)² · 2²ᵉ ≥ C² |n|² |z|²` | `n · z < 2⁸⁷`: left `< 2³⁸⁸`, right `< 2²⁸⁰` |
| cylinder and sphere: hit over the line (§4.5) | closest approach from exactly formed operands | in the 10⁻⁶ mm band: the skew-line forms | `(O − V) · (d × a)` `< 2¹⁵⁴`, squared `< 2³⁰⁸`; sphere `< 2²⁴²` |
| the certified entry `q(j · 2⁻⁴⁰) > r²` (F8-19) | — | in the band: bisection with exact evaluations | scaled ray point `< 2¹¹⁶`; `|W × a|² < 2³⁰⁰` |
| the ends of the cast interval and a cylinder root's membership in its axial interval (§4.5; findings r7-3, r7-4) | binary64 root and axial parameter | when within 2⁻³⁰ of an end, or 10⁻⁹ of an axial limit: `q` at `t = 1` and at the rational interval ends `t_a`, `t_b` (denominator `d · a`), the end pose's plane distance, compared with `r²` | `q(t_a)`, `q(t_b)` cleared of their denominator: left `< 2⁴¹⁶`, right `< 2⁴⁰⁸`; at `t = 1` `< 2³⁰⁰` |
| start contact classes; the touching block (§4.5) | segment–triangle distance | within 10⁻⁶ mm of a class boundary: exact rational `δ²` (point–plane, skew segment–edge and point–point forms); the blocking sign from the exact closest-point direction | `n · (P − V) < 2¹⁴²`, squared `< 2²⁸⁴`; right `< 2²⁵⁰` |
| grid containment (§5.2) | the existing parity test | always: parity edge signs and the ray–plane side | `i128`: `< 2¹²⁴` |
| grid distance against `r`; door occupancy; stance and start clearance (§5.2, §6.2, §4.7, §8) | segment–triangle distance | within 10⁻⁶ mm: exact rational `δ²` as above | `< 2²⁸⁴` |
| the airborne crossing `n · z₀ > 0`, `n · z₁ > 0`, `h₀ ≥ −τ`, `h₁ ≤ 0`, `h₁ ≤ h₀` (§4.6; finding r7-8) | — | always, per triangle: the signs of `n · z` at **both** poses first (a non-positive one fails the triangle, no division), then `10⁶ n · (p − V)` against `τ (n · z)`, and `h₁ ≤ h₀` cross-multiplied by the two positive `n · z` | `< 2¹⁴³`; cross products `< 2²¹⁰` |
| the support height `z_p` (§4.6) | — | always: the plane's rational height at `f₁_xy`, rounded (F8-11) | `< 2¹⁴³` |
| the step limit `c_z − f₀'_z ≤ g` (§4.6) | `c_z` from the contact | `c_z` quantised (F8-11), compared in s-units; the pinned 1 µm boundary is 3,600 s-units, far above binary64's error | `i128` |
| sensor boxes, the departure path, door origins in the shaft, locality; building `ρ_c` and `ρ_s` | — | always | `i128`: positions `< 2⁸⁵` plus extents `< 2⁵⁴`; reach squares from `interior` and pack coordinates `< 2⁵³` s-units (§3.4): `< 2¹⁰⁸` |

Every bound leaves at least 96 bits of the 512; a debug assertion checks it, and PR 2's tests drive each predicate at
its bound-maximal admitted inputs on both targets. **Pinned** (finding r6-5): edges `(N, 1, 0)` and `(0, N, 1)` with
`N = 2³¹ − 1` (primitive normal `(1, −N, N²)`), the 37° carried up-axis `(200605, 0, 266212)` and the binary64
`cos 50°` — 267- and 266-bit operands in the squared comparison, decided in `I512` and equal on both targets.

Grouping the probe's contacts (10⁻⁹ in `t`, 1 µm in `c`) and the planar features' validity are binary64 by design:
deterministic on both targets under the no-FMA contract, with no boundary claimed beyond the oracle's agreement.

**Witnesses** (`scripts/check_determinism.ps1`, a `walk` line each): 1,000 seeded casts (fractions and normals as
bits); review r5's two tangent witnesses; a 10-minute C2 walk (state hash every 600 ticks); a jump; a jump from an
accelerating carriage; a stair climb; a ramp crossing; a 45° slope walk; a lift ride with the ground contact; a frame
switch both ways on a rolled ship; a BVH build digest per section; the wall-interior cast.

## 10. Tests and exit checks (Part A)

Each test sits in the PR that first makes its promise.

### PR 1 — data
- The archive test (§3.5) on LIVE `4.10.201.48085`, every value it names printed.
- Codec round trips; refusal at each admission bound with the field named (the ladder's empty climb interval, illegal
  mount heights, `animationTravelDistance` 0, a played clip at speed 0, a radius below 10 mm, `airControl` or
  `airResistance` ≠ 0, a spherical environment grid, an aperture bound to two lifts, an aperture in two roles of one
  lift — gate and gateway, gate and landing door, landing door and gateway — named by lift, stop and aperture
  (finding r7-12), a spread below 20,000 µm, an `interior` position — a sensor corner, a stop, a door origin, a ladder
  or exit end — at `2³¹` mm, accepted one millimetre inside (finding r7-13)); a ship
  without `interior`, a walker without `actor` and an environment without its `interior` refused; an older bundle
  refused.
- **The amended F10 contracts** (finding r6-1): a record without a world and with a bundle accepted, one without a
  bundle refused; an environment input of `environment` + `interior` accepted, one with either missing or an extra
  section refused; session admission accepts an `interior` keyed to an environment id and refuses one keyed to
  nothing, and a bundle where a vehicle and an environment share an id.
- `environment_frames` gives `c2_hangar`'s hangar frame its grid; a world-frame grid and an `interior` grid that differ
  refuse the bundle.
- **Every reader of the record and bundle** (finding r7-1; §3.5's list): the game's `FUCPrepared::Problem` accepts a
  worldless record with a bundle whose inputs are environments, vehicles and the actor digest in order, and refuses one
  without the actor digest, with the world digest where there is no world, or out of order; `scenario-verify` passes a
  worldless record with no placements (no world-section dereference) and refuses placements without a world;
  `sim-pack-merge`'s `check_bundle` admits the worldless bundle.
- **The production path**: normal prep of `c2_hangar`, `golem_showcase` and `phase1_route`; then on **the same
  recorded bundle** the game's shallow check, the deep check, `scenario-verify`, and an offline session opened on that
  exact artifact; digests equal on both targets.

### PR 2 — the motor, doors and lifts (`UC_CAP_WALK`; synthetic packs in `uc-pack`'s fixtures; real packs in ignored tests)
- **Speeds** (scoped by finding r6-14). For the Player's rates (50/s) and any `k_i` with `(1 − k_i/60)³ ≤ 0.01`
  (`k_i ≥ 47.1/s`): each gait and direction reaches `v_des` exactly and within three ticks to 1 %: forward sprint
  432,000,000 v-units, strafe at RunFast 251,100,000, crouched forward RunFast 138,000,000; stopping likewise. For
  synthetic rates 1/s, 29/s and 30/s the closed form `(1 − k_i/60)ⁿ` within the rounding and the stated residual; for
  `k_i = 0` the relative velocity unchanged. `|v_des|` at 45° and the speed limit: 6,000,001,857 within the registered
  bound.
- **Support transport** (findings r7-5, r7-10). **A stationary rider through an admitted fast ascent** (a synthetic
  lift cruising at 40 m/s, 667 mm a tick, and at the admitted 100 m/s) stays grounded on a flat deck at every tick, and
  **a 591 mm tread on that carriage** is still refused from a standing start beside it; **a full rotation** of a deck
  at 30°/s with its point 10 m from the pivot, the walker at zero input: its feet back at the fixed deck-local point
  within 0.1 mm, against the outward drift the instantaneous point velocity gives; the velocity inherited on release
  equals the last tick's displacement.
- **Velocity law** (finding r5-7). The §4.3 witness tick by tick; the sequence consumed when airborne, without
  `useJump`, at `g_z ≥ 0`; **a jump on an accelerating leg** (the takeoff moves `w_k + v_j` on a ramp tick with
  `w_k ≠ w_{k−1}`); a rider's feet on the carriage at every tick of an accelerating and a braking leg; **a grounded
  walker with live input entering zero gravity** (the airborne law: velocity kept, input ignored, no probe); a support
  destroyed, re-created and opened under the feet (an aperture) — the airborne law that tick; no jump on the tick after a
  relocation. **Endpoints** (finding r6-2): a walker on a horizontal ramp endpoint that opens into a vertical one (the
  support invalid that tick, no jump); a support on an object without open triangles survives its aperture's change; a
  walker supported on an open ramp at stage 5 whose sensor window closes it at stage 6, **checkpointed at that tick**,
  restored, and airborne the next tick. **A rider jumping on a lift's final moving tick** (takeoff with the arrival
  tick's displacement, finding r6-11).
- **Steps, ledges and falls.** A step of 589,999 µm and **exactly 590,000 µm** climbed (the tread tangent to the
  probe's former start, finding r6-10) and 590,001 µm refused (Stand), each **from both triangle
  orders of the tread's edge and from horizontal approach offsets of 0, 50, 100 and 120 mm** (finding r4-2);
  **stationary standing feet 0, 50, 100 and 120 mm short of a 591 mm tread, held for 120 ticks each: grounded on the
  floor at every tick, never on the tread** (finding r5-3); the same while walking slowly toward it; a jump beside a
  1.1 m box (no landing on its top: the feet never cross it) and onto a 0.5 m box (lands); 349,999 / 350,001 µm crouched;
  a 0.2 m staircase up and down at RunFast; a 0.6 m drop; an overhang; stepping off a ledge under a low ceiling; a 0.1 m
  ledge; a fall at 2⁴⁰ v-units onto a floor; after a relocation, landing on the next tick on a flat floor and on a 45°
  slope walking uphill; **immediately after a membership change, on supports translating up and down at 2 m/s** (a
  carriage and a ship), landing on the next tick by the relative crossing (finding r6-4); **a deck rotating through
  vertical on the landing tick** (not a candidate that tick, no division; finding r7-8); **two supports coincident at
  the tick's end** with different support velocities — one crossed, one approached from below — in both ordinal orders:
  the crossed one is the support (finding r7-9); the smallest admitted probe
  (spread 20,000 µm) on a step, a ledge and a slope.
- **Rollback and blocked** (finding r5-8). A step under a low ceiling (not climbed, the feet back at `f₀`, the support
  re-validated there) and the same after the starting support moved during the tick; **an upward-moving support under a
  low ceiling obstructing the adjustment at `f₁` and at `f₀`**: one rollback probe, the blocked outcome, `walk_blocked`
  counted, termination at every tick of 600; an airborne landing under a ceiling one skin too low (blocked, grounded,
  never sinking).
- **Slopes.** Synthetic actor sections with `maxClimbAngle` 30°, 50° and 70°: ramps one integer step either side of
  each (exact walkability); review r6's 267-bit walkability case (§9.3) on both targets; flat → ramp → flat; a ramp edge shared by a walkable and a non-walkable triangle (walkable,
  whatever the order); **the feet-to-plane distance at most one s-unit at every tick** walking up, down and across
  planar 30°, 45° and 50° slopes (finding r5-8).
- **Clearance, contact at the start and grazing.** After every tick no triangle outside the overlap set is closer than
  `r − 0.5 mm`; after a hit with `t' > 0` the stated clearance; grazing travel along a wall at `|d̂ · n̂|` 10⁻², 10⁻³
  and 10⁻⁴ for 600 ticks; a capsule whose axis crosses a triangle and one inside a door slab leave in either direction;
  a touching capsule is blocked inward only; starts at each class boundary ± one s-unit.
- **Narrow phase** against the oracle (§4.5) with no grazing exception, the pinned witnesses decided identically on
  both targets, the face-grazing interval and the infinite-cylinder start among them (finding r6-7); every exact
  predicate at its bound-maximal admitted inputs (§9.3). **Broad phase and contact query** against brute force,
  including the C2's open ramp beyond its hull box, the carriage at the ground contact, the vacated gate position and a
  sensor outside the contact reach (finding r6-6).
- **Locality** (finding r5-9): **a walker at the admitted extreme of its own environment frame** (near `i64::MIN` mm on
  each axis in turn) whose environment triangles are near the origin: every query shape (sweep, probe, stance
  clearance, grid test, door occupancy, sensor) rejects the environment without narrowing, no overflow, the walker falls
  freely, on both targets; and a walker near the origin with an unrelated ship at the opposite admitted extreme (round
  4's case).
- **Stances.** Each change refused where the new capsule does not fit.
- **Commands.** §2.3's cells; `UC_CLAIM` on a walker: `UC_BAD_COMMAND` at admission in a bound session, `DENIED` in an
  unbound one, its lane receipt recovered and restored; §7.3's tests.
- **Gravity.** A ship-frame walker stands in deep space with the C2's grid, floats without one; on a rolled ship with
  its own grid; zero and tilted gravity; in `c2_hangar`'s hangar frame the source is the environment's grid.
- **Relocation and crossings.** §5.2's equality tests at 0, `r/2`, `r`, `r + 1 s-unit` from both memberships (finding
  r5-10); 20 crossings down and up a synthetic ramp: exactly 20 relocations; the rolled-ship tests; a parent ship at
  500 m/s rolling at 5°/s: the frame-local walk bit-identical to the stationary one; stepping out of a ship yawing at
  30°/s: `Ω × r` in the velocity, `angular` zero, support cleared; an F5 body crossing and a ship crossing in one tick;
  an exhausted membership epoch refuses the crossing and `Place`; a refused carry stops the move; §5.2's F5 and F6
  cases (an aboard walker across a quantum arrival, entry on the carrier's arrival tick, an `OutOfRange` walker;
  finding r6-9).
- **Stale epochs.** Inputs for the old membership after a crossing and after a `Place`: all `STALE`; §5.4's measure,
  at execution in log order, over the crossing tests and the corpus: zero, with its two pinned cases (finding r6-12).
- **Doors and sensors.** An initially open door is open from tick 0; `UC_DOOR_ORDER` open blocks until
  `k − since ≥ open_ticks`; close blocks at once; **a close on the exact tick a walker moves through the doorway** is
  deferred at stage 1 and the walker is never blocked by it; the deferral ends when it leaves; **a deferred close
  reopened** (the collision stays open, no opening clip blocks); `locked` overrides a sensor; a sensor opens its door from
  the next tick and closes `exit_delay` after the walker leaves; two sensors with different delays on one aperture (the
  later-ending window wins); a lift-bound door refuses `UC_DOOR_ORDER`; a sensor and a multi-door lift phase on the last
  reserved rows; a ship `Create` beyond the reserve `DENIED`; **the golden pair** (§2.4).
- **Lifts.** The plan for every tick of every C2 leg and corner cases against an exact rational oracle. The phase
  machine on the C2 from the **cold state** (Idle at the hold, doors closed): one `UC_LIFT_CALL` for the hold opens the
  gate and landing door (open collision after their clips) and the walker walks in (finding r4-1); calls queued and
  refused; Closing → Gateway → departure → Moving → Opening → Dwell → Idle with every duration from data; **a new call
  during Gateway** leaves `dest`; zero-duration doors and a zero dwell settle within the tick; a walker in the path holds
  departure. **Finding r5-6**: an **initially open lift gate** (a synthetic lift) closes at Closing and the lift departs;
  a **zero-duration gateway** opened and departed from within one stage 4; a walker standing in the gate during Closing
  (the close deferred, departure blocked until it leaves, then the lift departs the next tick); **a walker held in the
  gate for longer than `max(open_ticks, close_ticks)`, and with two zero-duration clips from the first deferred tick:
  checkpointed, restored, and the tick on which the close and the departure resume asserted** (finding r6-3); **five
  queued stops with zero-duration doors and dwell and a zero-travel contact at each departure, settled in one tick
  within the bound** (finding r6-11); **the first permitted departure** after a long gate deferral cleared at `K`: `K + close_ticks` (a 60-tick clip),
  live and after a restore at `K` (finding r7-7); **a closed door in the shaft** outside the lift's roles: the leg waits
  with it closed and leaves once it is open, and with it opening, once its clip ends (finding r7-11); **`UcLiftState`
  before and after a restore** on a descent tick and on the arrival tick, with zero-duration Opening and Dwell settling
  into Idle: identical, `vel` included (finding r7-6); `UcLiftState.vel` on the departure, ramp, descent and arrival ticks against the
  offsets; restore in every lift phase, including a held departure and a Closing with `dest` set.
- **Ground contact.** On the landed C2 in `c2_hangar` (the prepared bundle through its record, §3.5): hold → ground stops on the pad short of the
  authored stop (WP-P5's 5.966 m and `N` = 268 within one tick and the cast's rounding), the rider stays supported,
  relocates to the hangar frame and steps off onto the pad; ground → hold starts from the contact; **a contact within the
  skin** (zero travel) arrives at once; with nothing under the carriage the authored stop is used.
- **Riders.** A ground-stop rider on a ship at rest, translating at 2 m/s and yawing at 10°/s: its velocity carried
  through the relocation and its support transport derived by the next probe; a walker on a moving ship's exterior is
  carried.
- **Timers** (finding r5-12). An unbound checkpoint at `K = u64::MAX − 8` (a low event watermark) with an input latch, a
  sensor window, a door mid-clip, a deferred close and a lift in Moving whose plan ends beyond `u64::MAX`, restored and
  stepped to tick `u64::MAX`: every completed state restores, nothing overflows, the next step is refused.
- **The prepared start** (`scenario-start`; finding r7-2): `player.start_seat` on the primary vehicle, `vehicle_index`
  0 in the record (`c2_hangar`: no placements; `phase1_route`: the pilot placement's vehicle); a `start_seat` naming no
  `Seat` pose refused at source load; `player_start` for `c2_hangar` (the C2 pilot seat's exit end) and
  `phase1_route` (the Golem's), at millimetre precision, grounded, its standing capsule clear; `scenario-verify` checks
  it; a seat whose exit end is blocked or has no floor refuses prep.
- **Real packs (ignored, at prep).** The C2: the N4 corridor loop (39 laps); the ramp crossings in `c2_hangar`;
  reachability of every automation waypoint by walking with scripted door and lift calls (the ladder's top waypoint is
  Part B's). **The Golem** on the Lorville pad of the route bundle: the path from its pilot seat's exit end to the
  hangar floor, with the frame switch.
- **ABI, checkpoint, corpus.** v3.3 and v3.4 publication callers; mixed coverage refused; `UcWalker`'s Part B bytes zero;
  the golden encoding (§2.4); malformed-field refusals of Walking and the ship rows, the PR 2 walker invariants
  (`pose_epoch ≠ 1`, nonzero `angular`, an `orientation` that disagrees with `facing`) and the global reserves with all
  rows initial (finding r6-8); new model-independent cases
  (`walk-*`: flat, stairs, slope, jump, jump-carriage, wall, frame switch, place, door, sensor, lift, ground contact);
  `check_determinism.ps1` equal on both targets; `UcLiftState` and `UcAperture` layout asserts at their `u64`
  generations (finding r7-14).
- **The frozen corpus across encoding 5** (finding r7-15; F6's pattern, WP-F6 §12 "The frozen baselines"). Equal
  hashes on both targets after regenerating expectations would let one regression pass on both, so PR 2:
  - adds a **test-only encoding-4 projection** (`uc_rules::encoding::project_v4`, `#[cfg(any(test, feature =
    "rebaseline"))]`): it decodes an encoding-5 registry, **asserts the F8 rows are the created ones** — no walker
    entity, every ship's sparse aperture and lift lists empty (every row initial) — and writes the encoding-4 layout
    without them; any field PR 2 adds to the witness row is removed the same way after the same assertion. F6's gate
    composes it with its `project_v3`, so F5's and F6's frozen comparisons keep running unchanged;
  - **classifies every case**: `NEW_IN_F8` lists the `walk-*` cases (asserted present in the corpus and absent from
    every frozen file); `CHANGED_BY_F8` lists each earlier case that F8 changes on purpose, with its reason — a body in
    a ship frame whose fixture's `interior` grid now gives gravity (§5.1), or a fixture whose content admission changes
    (the built-in fixtures gain their `interior` and `actor` sections; where a fixture digest enters a witness row, the
    projection maps the new digest to the old after asserting the new fixture is the old plus those sections only); the
    gate asserts each listed case **does** differ, so the list is exact, and that no case is skipped by not being
    found;
  - **freezes F6's merged run** (encoding 4; `corpus/baselines/f8-pre-reference.json` and `-substitute.json`, by
    `freeze_a_witness_file` from that run's `expected.json`): every case outside `NEW_IN_F8` and `CHANGED_BY_F8` equals
    it byte for byte after the projection, **under both flight models**; each `CHANGED_BY_F8` case's new witness is
    reviewed with the rule change (WP-N2).
- **Bounds** (§9.2) on both targets.
- **Cost.** µs per walker-tick (release, Windows and Arch), 1,000 walkers on the C2 pack in the hold and the hangar,
  walking and turning, p99, against **25 µs** (Declared from the crowd cap of 32 per hub: 0.8 ms of a 16.7 ms tick);
  BVH build time and memory. A miss is reported and investigated before Part B's design review.

## 11. Register rows (`docs/04-persistent-universe.md` §4; Part A)

PR 1 and PR 2 bring in these rows. Part B's settled decisions (§16) become rows when its design is reviewed.

| Row | Value | Provenance | Disposition |
|---|---|---|---|
| Single session | walkers, their ships' doors and lifts in one session; mapped doors and lifts as session commands without the registrar | **Declared** (WP-F0's single-session gate) | Phase 2 revisits (§18) |
| Walker stances | first matching rows for Stand (`Stand_NoWeapon`), StandArmed, Crouch, Ladder, Seated; unarmed in Phase 1 | values **Sourced** (`sub_142f32530`); selection **Declared** | pending owner Q2 |
| Capsule reading | radius `size[0]` (≥ 10 mm), half-segment `size[2]`, centre `heightCollider`; extents in record order; `size[1]`, `pivot`, `groundContactEps` unused | names **Sourced** (`sub_145b86550`, `sub_145a0aa40`); reading **Declared** | adopt; revisit on an in-game capture |
| Leg gap and steps | the climb beyond the support's own transport — from the transported starting feet to the probe's actual contact point — at most `g = hc − h − r` (590 / 350 mm); feet at the support plane's height at the committed feet, clamped to the contact and the span; swept vertical adjustment; an obstructed step-up undone with one rollback probe and a blocked outcome | **Declared** | pending owner Q3 (feel) |
| Ground probe | sphere of radius `min(spread) ÷ 2` (spread ≥ 20 mm), swept once from `max(f_s, f₁) + g + 1 mm` (`f_s` the transported start when grounded) to `f₁ − g` (grounded) or `f₁` (airborne, whatever `vel_z`); multi-hit, refused groups passed over; candidates decided per triangle (walkable and within the step limit, or crossed: the plane facing up at both poses, the feet crossing it relative to its start and end poses, within 1 mm), the support the passing triangle least by `(member, object, endpoint, triangle)` | **Declared** | adopt |
| Walkable slope | the actor's `maxClimbAngle` per triangle, exact `I512` comparison (width proved) against the binary64 cosine; `minFallAngle`, `minSlideAngle` unused | value **Sourced** (`sub_145b7d3b0`); test **Declared** | adopt |
| Velocity law | support (with its endpoint) revalidated each tick; grounded exponential approach at `inertiaAccel`/`inertia` (50/s; 0 keeps the relative velocity) relative to the stored support velocity, then this tick's support velocity added; jump inherits it; gravity from the next tick; airborne gravity only (`airControl`, `airResistance` admitted only at 0), also on support loss and `g_z ≥ 0`; `|v_des| ≤ s (1 + 10⁻⁶)`; ±2⁴⁰ v-unit saturation | rates **Sourced**; law **Declared** | pending owner Q3 |
| Gaits and scales | six gaits, default `FastRun`; direction classes; zero-speed fallback; slope scale 0 required | values **Sourced**; selection **Declared** | adopt |
| Jump | `√(2 |g_z| jumpHeight)`, sequence-consumed, Stand or Crouch, `g_z < 0`, not on the tick after a relocation | height **Sourced**; law **Declared** | adopt |
| Contact rules | 1 mm skin backed off along the normal's projection; 4 slide iterations; a refused carry stops the move; penetrated triangles (deeper than 0.5 mm) left out, touching ones block inward by a motion-independent normal, neither swept; cylinders and spheres by closest approach from exactly formed operands, exact decisions and certified entries in a 10⁻⁶ mm band; exact fallbacks for every pinned binary64 boundary | **Declared** | adopt |
| Locality | every member of every query rejected per axis in exact `i128` before any narrowing (environment by its root AABB, ship by its full contact reach, carriage by its AABB, sensors by the sensor reach) | **Declared** | adopt |
| Stage exclusions | F5's and F6's exclusions kept (Transit, settled, `OutOfRange`: no sample or crossing as those packages say; an `OutOfRange` walker skips F8's crossing too); walker crossings after every F5/F6 stage-6 step; F8's interior steps (lifts, sensors, deferrals) run for every live ship | **Declared** | adopt |
| Support transport | the deck point under the feet carried from the support's start pose to its end pose (rotation included), not the instantaneous point velocity; inherited as the velocity on release; support cleared at every relocation | **Declared** (F4's link algebra) | adopt |
| Walk input and commands | hold 1–60 as an elapsed timer; fenced by frame, membership, pose epoch; move survives a crossing, facing does not; §2.3's table, plain `DENIED` results; F1's test-seat commands keep `trusted_ok` | **Declared** | adopt |
| Walker order and authority | walkers after ships and lifts; no walker–walker contact | **Declared** | Phase 2 revisits |
| Walker relocation and membership | point velocity, `angular` 0, facing re-projected, support cleared, one checked increment per relocation; entry by axis containment in the closed grid, exit by containment false and axis-to-grid distance `> r`, on the ship's capsule; one ship crossing per tick after F5's | **Declared** | adopt |
| Ship and environment grid gravity | a ship frame's own nonzero, non-inheriting grid gravity over the whole frame (amends WP-F5 §3.1); an environment's own grid (box or whole frame; spheres refused) for `environment_frames` (amends WP-F4 §6) | values **Sourced** (`sub_142785270`, `sub_142987550`; F3's extractor); extent **Declared** | adopt |
| Zero and tilted gravity | `g_z ≥ 0`: the airborne law, no probe; tilted: upright capsule, `g` ignored by the grounded law | **Declared** | adopt (no route case) |
| Doors and sensors | `UC_DOOR_ORDER` (24) on the ship's lane with the actor in the payload; exact receipts by F1's one-outstanding-request guarantee, otherwise reconciliation with current state from the publication; effective = target, or an unlocked sensor window, re-evaluated when its inputs change; lift-bound apertures by the lift's target only; settled from tick 0; open collision once the clip ends; a close blocks at once unless a walker is in the doorway when it is decided (stages 1, 4, 6); reopening a deferred close keeps the collision open, and a deferred row carries no clip age; sensors by capsule AABB, the later-ending window kept; rows reserved at `Create` and the totals recomputed at restore; hangar doors fixed | durations, sensor boxes and delays **Sourced/Read**; timing **Declared** | adopt |
| Lift phase machine and plan | `UC_LIFT_CALL` (25) as a session command; the queue (5), the shared open operation, a committed destination from Closing, nearest-in-direction choice, door and gateway phases by lift targets applied at once, `OpenWaitTime` dwell, settling within the tick (at most `6 (q + 1)` steps), the signed displacement from before and after offsets, stored and published, the departure check (each required door's own closing clip finished; no closed or moving door of the ship in the shaft, by door origin as `SweepLiftLeg`), the ground contact (zero travel arrives at once), the discrete trapezoid; `QueueWaitTime`, `IdlingPeriod` carried unused; riders by support transport; no pushing; gate, landing doors and gateways of one lift disjoint | `MaxSpeed`, `EasingDistance`, `OpenWaitTime` **Sourced**; logic, shape, ground contact **Read** (WP-P5); the rest **Declared** | adopt |
| Timers | every timed state as start and duration, compared by elapsed ticks; F1's tick counter the only exhaustion | **Declared** | adopt |
| `Place` | a relocation with one increment and a discontinuity | **Declared** | adopt for Phase 1; cheat checks in Phase 3 |
| Prepared start | `player.start_seat` on the primary vehicle (`vehicles[0]`; the pilot placement's where there are placements) resolved at prep by `scenario-start` to a grounded, clear millimetre pose at the exit end of the attachment's initial state in `player_start` | **Declared** | adopt |
| Walker admission and reserved capacity | §3.4; 65,536 aperture and 4,096 lift rows reserved at ship `Create` and recomputed at restore; every `interior` position within ±2³¹ mm | **Declared** | provisional → Phase 3 (as F1's limits) |
| Broad phase | median-split BVHs (per section with both aperture endpoints, per carriage translated), ≤ 8 per leaf, ≤ 2²⁰ triangles per section | **Declared** (outcome-neutral) | adopt |
| ABI v3.4, encoding 5, checkpoint v7 | commands 22, 24, 25 (`UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`), 23 reserved; `UcWalker` 176 B (bytes 68–175 reserved), `UcLiftState` 80 B, `UcAperture` 48 B (generations `u64` on the wire, WP-F1 §3), `UcStatus` 104 B; sparse ship rows with ordinals; `UC_CAP_WALK` (PR 2), `UC_CAP_WALK_GRANTS` reserved; `RULES_VERSION` 5; F6's event bound unchanged | **Declared** | adopt |
| Rounding | rows F8-1 to F8-13, F8-17, F8-19 (F8-14–16, F8-18 reserved for Part B) | **Declared** | adopt |
| Verification | 25 µs p99 per walker-tick | verification only | — |

## 12. What stays Declared (Part A)

| Item | § | Trigger | Consequence | Test (§10) |
|---|---|---|---|---|
| Capsule reading; `size[1]`, `pivot`, `groundContactEps` unused | 3.1.2 | the client reads them otherwise | another capsule or ground tolerance | PR 1 archive; PR 2 stances |
| Step limit on the contact point; feet on the support plane; undone obstructed steps; the blocked outcome | 4.6 | the client steps lower; a step under a low ceiling; a support rising under a ceiling | climbs up to 590 mm; an obstructed step costs the tick's horizontal move; a walker under a too-low ceiling stands where it is | PR 2 steps, rollback |
| Stage exclusions kept; interior steps on every live ship | 4.1 | a ship in Transit or settled; an `OutOfRange` walker | doors and lifts aboard keep timing; the walker does not cross that tick | PR 2 crossings |
| Ground probe sphere, contact groups, pass-over, airborne crossing within 1 mm relative to the support | 4.6 | the client's spread probes differ; a jump beside a ledge | edge and ledge support differ at the margin; no landing above the feet's path | PR 2 ledges, slopes, steps |
| Inertia and jump laws; support revalidation; no air control or drag (refused unless 0); saturation | 4.3, 9.2 | the client's step differs; a long fall; a lost support | acceleration within ~50 ms; 526 mm apex; airborne on support loss; a numeric terminal speed | PR 2 speeds, velocity law, bounds |
| Zero and tilted gravity | 4.8 | zero-g or tilted gravity | floats with its last velocity; upright capsule | PR 2 gravity |
| Unarmed stances | 3.1.1 | a drawn weapon | the capsule centre 1.10 m instead of 1.05 m | PR 1 |
| Single session, no walker contact | 2.1, 4.1 | a second session; crowds | nothing is shared; walkers pass through each other | PR 2 corpus |
| Commands by mode | 2.3 | F1's commands on a walker | plain `DENIED`, or `UC_BAD_COMMAND` at a bound admission for the test seat | PR 2 commands |
| Contact rules | 4.5 | a door closing on a walker; grazing travel; long grazing passes | never stranded, may pass through what it penetrates; grazing keeps less than 1 mm but never penetrates 0.5 mm; exact decisions in the 10⁻⁶ mm band | PR 2 clearance, narrow phase |
| Failed carries stop the move | 4.4, 4.6 | a link refusing a carry | the walker stands still that tick | PR 2 relocation |
| Support cleared at relocation | 5.2 | every crossing | one airborne tick; no jump on that tick | PR 2 velocity law, relocation |
| Grid hysteresis | 5.2 | a walker within `r` outside the grid | keeps its membership | PR 2 crossings |
| Latched move across a crossing | 4.2, 5.4 | every ramp crossing | up to 6 ticks with the carried facing | PR 2 |
| Door timing; deferred close; sensors by AABB; hangar doors fixed | 6.2 | a door mid-clip; a walker in a closing doorway; a capsule near a sensor corner | closed while moving; a close waits for the doorway; a sensor may trigger early by the AABB's slack | PR 2 doors |
| Lift machine: no batching or idle return, settling, zero travel, no pushing | 6.3 | the client's batching; zero-duration data; a contact within the skin; a walker in the path or the gate | timing differs by the plan and the missing batch wait; departure waits for a clear path | PR 2 lifts |
| Prepared start from a seat at its initial attachment state | 8 | a scenario wanting a hangar waypoint | not available (a seat only) | PR 2 start |
| Unused fields (`Mass`, `maxVelGround`, `timeImpulseRecover`, `minFallAngle`, `minSlideAngle`, `size[1]`, `pivot`, `groundContactEps`, `QueueWaitTime`, `IdlingPeriod`) | 3.1, 3.2, 6.3 | a later package needs them | carried and validated, no effect | PR 1 archive |

## 13. Owner questions (pending with the owner)

1. **"Walk out" at Lorville.** F8 reads WP-F0's gate as walking out of the Golem into the Lorville hangar (§5.3).
   Walking onto Hurston beyond the hangar needs city geometry (cut by decision 6) and terrain collision.
   *Recommendation:* the hangar reading for Phase 1. *Affects:* PR 4's route run only.
2. **Unarmed capsule.** The walker uses the `NoWeapon` stance rows always (radius 0.36 m); drawing a weapon (WP-P2) does
   not change the capsule. *Recommendation:* yes for Phase 1; armed stances with on-foot combat. *Affects:* nothing in
   PR 1's format (StandArmed is extracted either way); a "no" adds a stance switch to PR 2.
3. **Feel.** The data gives near-instant acceleration (full speed in about 50 ms), a 0.59 m step and no air control.
   F8 follows the data; the owner walks the C2 in PR 4 and may ask for a declared change through the register.
   *Recommendation:* follow the data, as the flight reference does (D21). *Affects:* PR 4's acceptance only.

## 14. Contracts PRs 1–2 amend

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kinds 7 `actor` and 8 `interior` (vehicles and environments); requirements; `actor-pack` |
| 1 | `WP-F0-phase1-plan.md` "Required sections", row F8 | a ship and an environment require `interior`, a walker `actor` |
| 1 | `WP-F4-flight-rules.md` §6 (the environment-frame fallback) | `environment_frames` gives each environment frame its `interior` grid |
| 1 | `WP-F10-scenario.md` (prep, the game's record check `FUCPrepared::Problem`, the deep check, `scenario-verify`) and `uc_rules::content`'s admission contract | a bundle for every scenario, a world only when defined; the actor pack recorded and its digest last among the bundle's ordered inputs; environment inputs of `environment` + `interior`; vehicle inputs with `interior`; one `actor`; placement checks only with a world; an `interior` keyed to a vehicle or an environment; the production-path acceptance (§3.5) |
| 1–2 | `docs/04-persistent-universe.md` §4 | each PR's rows of §11 |
| 2 | `WP-F1-entity-registry.md` §1, §3, §4 | `Kind::Walker`; encoding 5 with sparse, ordinal-keyed ship rows, checkpoint v7; ABI v3.4 (`UC_CAP_WALK`, `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`, command 23 and `UC_CAP_WALK_GRANTS` reserved, the walker create, `UcWalker`, `UcLiftState`, `UcAperture`, `UcStatus`); the commands table |
| 2 | `WP-F5-gravity-atmosphere.md` §3.1 | the ship-frame grid row |
| 2 | `WP-F6-quantum-leg.md` §12 (the frozen baselines) and `uc-conformance/src/rebaseline.rs` | the frozen comparisons go through `project_v4` then `project_v3`; F8's cases classified (`NEW_IN_F8`, `CHANGED_BY_F8`); F6's merged run frozen as `f8-pre-*.json` (§10 PR 2) |
| 2 | `WP-F10-scenario.md` (definition and prepared record) | `player.start_seat` on the primary vehicle, `player_start` (`vehicle_index` 0, seat, feet, facing), `scenario-start`; the game's record check and the deep check require and re-derive it |
| 2 | `docs/04-persistent-universe.md` §2.2 | walking is the Rust motor (the game's switch is PR 4's, §16) |

# Part B — fixed scope, designed before PR 3 (PRs 3–4)

## 15. Scope, exit items and the room Part A leaves

### 15.1 Scope

Part B is PR 3 (seats, ladders, walking samples and the observer, registrar retention) and PR 4 (Unreal, after F9).
It delivers F0's remaining exit items: ladder and seat automation, the live-path lift and door automation, the frame
switch through the live path with the sample half of the stale-epoch measure, the observer within 50 mm and the
registrar bounded over an hour (the table at the top). Its design — state, encodings, numeric contracts, rounding rows,
tests, register rows — is written into this brief against what PR 2 built, replacing §16–§17 with design sections, and
is reviewed before PR 3 starts. Every open item of §17 is answered by that design or explicitly deferred with its
consequence.

### 15.2 Interfaces Part A reserves

| Interface | Part A (PR 2) | Part B |
|---|---|---|
| Command 23 | reserved; refused at admission | `UC_SEATING` (system) |
| `UC_WALK` action 1 `MountLadder`, `action_ref`, `action_end` | admitted, executed as `DENIED` | the ladder mount |
| Walker modes 1–5 | reserved; restore refuses them | Ladder, Transition, Seated, SeatPending, SeatHold |
| Encoding tags `ladder`, `remount`, `transition`, `seat` | present, always 0 | their contents: an extension of encoding 5 if every PR 2 checkpoint restores unchanged, else the next free encoding and checkpoint numbers |
| `pose_epoch`, `transition_seq` | 1 and 0 | advanced by `UC_SEATING` and transitions |
| `UcWalker` bytes 56–63 and 68–175 | zero | `transition_seq`, the ladder, seat and descriptor fields |
| `UcStatus.registrar_skips` | zero | counts skipped registrar reads |
| `UC_CAP_WALK_GRANTS` = 131,072 | reserved, never advertised | advertised by PR 3 |
| Rounding rows F8-14, F8-15, F8-16, F8-18 | reserved | ladder rates, transitions, samples, the dismount composition |
| Actor stance rows Ladder, Seated; `interior` ladders and seats | extracted by PR 1 | used; Part B may extend the ladder and seat parts (a new `interior` schema), never what Part A reads |
| Exact predicates, locality rejection (§4.4, §9.3), the walker relocation (§5.2), the timer rule (§6.4) | defined | reused by every Part B query, relocation and timer |
| The motor | runs every walker | runs only walkers in Walking |
| Event bound | unchanged; F8's caller commands within the callers' 128 | one registrar system command per live entity per tick keeps 196,992 (amends WP-F6 §8.1's derivation text) |
| `UC_POSE` `Use` samples | unchanged | retired under `UC_CAP_WALK_GRANTS` |
| `uc_restore` | offline only | unchanged |

## 16. Requirements and settled decisions

Each area lists what it must achieve and the decisions rounds 1–5 settled, which its design keeps unless a review
finding overturns one.

### B1 — Seats, transitions and pilot gating (PR 3)

**Must achieve.** F0's seat automation: on `c2_hangar` from the prepared start, enter the C2's pilot seat, stand up,
regain floor contact; the Golem's pilot seat exit on the route. A pilot flies only while seated.

**Settled.**
- The registrar decides seats and flight control (WP-N5, WP-F4); keys are **F9's** incarnation-keyed seat and
  flight-control resources (WP-F1 §6), with each seat's `Seat` pose ordinal and pilot flag in F9's catalog; F8 defines
  no registrar keys, catalogs or keyed calls. Until F9 merges, PR 3's tests use a test catalog of the same shape.
- The rules take the registrar's **latest** seat state as the system command `UC_SEATING` (23): walker incarnation;
  seat `(ship, generation, pose)` or none; `pose_epoch`; applied only when the epoch advances; at most one per walker
  per tick, submitted by the host with no lane or receipt in a bound session, refused from callers there, accepted with
  a receipt in an unbound session and ingested from a corpus through the host's system path. The guarantee is replay
  exactness; a skipped read delays the effect (counted); missed states are not reconstructed; a claim and release
  between two reads leave the walker walking two epochs on.
- **SeatPending** until resolvable — incarnation live, pose present, walker in that ship's frame or relocatable into it,
  feet within 4 m per axis — never bypassed; the rules never release on their own; the game shows "Seat unavailable"
  and the next use key releases. **SeatHold** when the exit is blocked, re-checked. Seated walkers are carried by the
  ship with no motor or collision.
- **Transitions** are linear over `D ∈ [1, 2¹⁶]` ticks with the facing on the shorter arc, start only within
  `T_MAX` = 16 m per axis, carry a descriptor (kind, ref, variant, start, duration, endpoints, facings, next mode)
  published in every baseline, and are sequenced by `transition_seq`.
- `Place` is `DENIED` while the registrar holds a seat, in a transition and in SeatPending.
- **Pilot gating** (amends WP-F4 §3): a ship's latched demand counts as zero unless the pilot holder's walker is Seated in
  a pilot seat of that incarnation.

### B2 — Ladders (PR 3)

**Must achieve.** F0's ladder automation on the C2: walk-in auto-mount at the foot, climb, top exit onto the top deck;
the Golem's ladders if its walk-out needs one (§5.3).

**Settled.** Every geometry and timing decision in the rules, following `SCLadderRuntime.cpp` and
`SCLadderRecords.cpp` (WP-P6 §3) where they are kept: the end by half height; the approach point by `radiusOffset`;
angles ≤ 0 disable their tests; the nearest eligible ladder; auto-mount by the rules on live movement when Walking,
grounded and standing; `MountLadder` for an explicit mount; climb rates from the loop's rise per rung with the sprint
scales; the runtime's order (the dismount tried at the advanced height, exits back, left, right with a clearance check,
then the ceiling); the foot variant by the climb's phase (on the unchanged C2 only the left-foot variant of the right
exit is reachable; both compositions are tested on fixtures); the remount delay kept in state; jump-off, slide, the
mid-ladder exit and `ResolveSpawn` re-placement not modelled.

### B3 — Walking samples and the observer (PR 3)

**Must achieve.** F0's "observer within 50 mm" at every display tick of continuous traversal (corridor loop, ramp
switch, lift with the ground stop, ladder, seat, a staircase), and the sample half of "zero stale-epoch applications".

**Settled.** Samples are produced by the host of the walker's session from canonical state, never by Unreal, and are
not canonical; `UcWalkSample` carries frame, membership, pose epoch, tick, position, velocity (mm/s), facing, mode,
stance, grounded, flags and a `seq` that never resets within a session; triggers evaluated independently each tick
(scheduled ≥ 20 Hz, change, support or snap, dead reckoning > 25 mm) with the pre-step sample so any velocity step lies
in one Hermite segment; ≤ 2 per tick; a 32-sample ring per actor in the registrar, cleared at attach; an observer in
the sender's session (Phase 1) with a 200 ms display delay, cubic Hermite, frame conversion by a 64-tick link history,
dead reckoning ≤ 6 ticks, delivery channels A and B; `UC_POSE` `Use` retired.

### B4 — Registrar retention, caps and retirement (PR 3)

**Must achieve.** F0's "registrar memory bounded over an hour".

**Settled.** Per-actor watermark retirement in id order, stopping at a pending id, after 1,200 ticks or beyond 64
decided rows; `UC_RETIRED` for ids at or below the watermark, with no outcome claimed; one row per request; fixed caps
(1,024 actors, 128 rows each, 128 queued, 65,536 leases and seat-catalog rows, 256 specs per catalog call checked before
allocation, a 32-sample ring per actor); leases never reclaimed by F8 (F9 reclaims destroyed incarnations'); the metric
is requested bytes, retained and peak, derived from the containers and measured by a counting allocator; no allocator
or physical-memory ceiling claimed.

**The hour proof's workload** (finding r6-15; restored from round 4's acceptance; the container design stays for
PR 3's review). A Rust test runs **216,000 ticks** under the counting allocator with: 64 actors attaching, detaching
and **reattaching** in turn; ship incarnations **created and destroyed every few seconds** with their seats claimed,
renewed, released and expired, and pilot seats with flight control; delayed lower request ids; more than 64 decisions
inside one retirement window; **retries on both sides of each retirement boundary**; and **samples every tick** for
every attached actor. It asserts at **every tick**: every count within its cap; **retained and peak requested bytes**
within their derived bounds; retries inside the guarantee return the original outcome, outside it `UC_RETIRED`; and
every non-retry outcome in the retained window equals a **reference registrar** without retirement or caps, wherever
no cap refused.

### B5 — Unreal integration (PR 4, after F9)

**Must achieve.** Automation green on `c2_hangar` from the prepared start (door, sensor door, the full `c2-lift.ps1`
sequence ported to the driver, ladder, seat); the Golem walk-out on `phase1_route`; 20 ramp crossings with 0 stale
applications; the observer within 50 mm in the game's session; replay of the session's log reproducing every state
hash; presentation independence (the same command log and hashes at 60 fps, 30 fps, with Unreal's collision and checks
disabled, and with clips at half speed); the registrar hour run in the game — scripted play (the corridor loop, a door
and a lift cycle every minute, the seat every five minutes with renewals) plus a second PIE client attaching and
detaching every ten minutes and a Garage ship re-created every five, `/grants/state` every minute, every count within
its cap at every sample and back at its post-reclamation baseline after each re-creation and reattachment, private bytes
reported (finding r6-15); the driver's game-thread cost ≤ 1 ms p99; the owner walks the C2 (§13 Q3).

**Settled.** PR 4 starts after F9's session content, identity and seat keys merge. An `ISCWalkerDriver` extension point
in the Runtime module (no game dependency) puts CharacterMovement in `MOVE_None` and presents the canonical walker;
the viewer keeps CharacterMovement. Unreal sends intents only: one `UC_WALK` per frame (hold 6 ticks; scripted runs
send tick-stamped intents), `MountLadder` on the use key, `Place` for respawns and automation teleports, door orders
and lift calls (`UC_DOOR_ORDER`, `UC_LIFT_CALL`) at once (recovered by §7.3's guarantee: the exact receipt with one request outstanding on the ship lane, else reconciliation with current state), seat claims and releases on the use key. The walker is created
by `UC_CREATE` at `player_start` in the ship frame of the primary vehicle's spawned incarnation (`c2_hangar`: its one ship; `phase1_route`: the pilot placement's; tested on both, finding r7-2). Door access applies Ship Link's policy to canonical facts (role, group, cargo flag,
the published `locked`, the walker's published frame) before sending (amends `docs/04-persistent-universe.md` §3);
mapped doors use no registrar write, no post-grant correction and no cargo relock — the cargo job sends explicit
orders; mapped lifts are presented from `UcLiftState` and `UcAperture`; ladders and seats play their clips inside the
published descriptors. Fall recovery, `FindCapsuleSpot`/`ResolveSpawn` as position sources and the noclip offer are
retired under the driver.

## 17. Open design items (requirements on Part B's design)

Round 5's findings in Part B's scope, each a requirement its design must meet (or defer with a stated consequence).
Numbers are round 5's (`out/review/f8-brief-astra5.md`).

| # | Area | Requirement |
|---|---|---|
| r5-5 | B1 | The pilot-seat restriction holds for **every** pilot-issued order: apply the physical-seat predicate to pilot-issued flight demands **and** F6's `UC_QUANTUM` orders in a walker-enabled game, preserving F6's autonomous progression of a leg already started. The legacy "holder without a walker" fallback is chosen by **session configuration**, not by a walker's absence, so `UC_DESTROY` of a pending walker cannot enable demand. Tests: pending → quantum order; pending → destroy → demand before lease expiry |
| r5-7 (seat part) | B1 | The velocity and support a walker takes on entering and leaving Transition, Seated, SeatPending and SeatHold: which tick's support velocity, airborne or re-probed at the exit end, consistent with §4.3's revalidation |
| r5-11 | B1 | A defined next state for every latest target in every seat mode: reacquiring the same seat during SeatHold (no exit retry left active while the registrar says seated); a release when `transition_seq` is exhausted, for the exit as for entries, mounts and dismounts. Checkpoint and replay both sequences |
| r5-12 (rest) | B1, B2 | `remount` and transition timing as start and duration under §6.4's rule (no `until` or `start + duration` sums) |
| r5-13 | B1, B5 | Which canonical attachment state (open or closed) supplies a moving seat's seat pose and exit end during use (the prepared start keeps the initial state, §8); seat-operated gateway doors: either driven by mapped demands from packed seat data in the rules, or disabled in the seat runtime under the driver with the required route proven clear. Tests: a moving attachment; a failed gateway clip |
| r5-14 (ladder half) | B2 | The runtime's side selection at a bottom mount (its sign on the climbing offset and facing), analog speed scaling and the fresh-input latch after a top mount: carried through restore, or declared as differences with the resulting endpoints tested, including the C2's right dismount from each side. (The lift half — `QueueWaitTime`, `IdlingPeriod` — is answered in §3.2) |
| r5-15 | B3 | Every sequence break inside a returned batch identified (a retained prefix followed by a newer run after a busy-post overflow), including breaks introduced by delivery, and reordering defined before the display cursor advances; the read call takes a registrar or session handle and returns explicit count and gap outputs (several registrar tokens can coexist in one process). Test an internal hole through the call |
| r5-16 | B4 | Atomic lease admission for a pilot claim: all missing keys (seat and flight control: up to two new rows) reserved at admission, or an atomic terminal capacity denial at decision time, with the retry outcome specified; delayed claims admitted together never exceed the cap. Verify fences, pose and row counts with zero, one and two slots free |
| r5-17 | B4, B5 | A terminal-read recovery path: a poll of a retired request distinguished from a request-zero baseline read; the game reconciles from the current fenced state and completes its callback once with an unknown historical outcome. Tests: a lost acknowledgement and a stalled terminal poll past retirement |
| r5-18 | B4 | The one-operation peak bound enforced in one session: the catalog call allocates after acquiring the registrar's guard (or the simultaneous scratch of a catalog batch and the tick worker's expiry is added to the bound); exercised with a placement overlapping expiry under the counting allocator |
| r5-19 | B5 | The independence comparison receives identical commands in all four runs: a tick-addressable grant transport for scripted seat intents (a due tick independent of wall time), and door policy evaluated against a specified canonical revision or at execution. Test a grant on an odd tick and a door use on a crossing tick |
| r5-20 | B5 | A replay header and `uc-bot` entry point for real-pack logs: the prepared bundle and its digest, rules and model identity, seed and starting state, command admission order and tick; both real logs (`c2_hangar`, `phase1_route`) reproduce the first publication and every later hash |

## 18. Out of scope, and the Phase 2 follow-ups

- **Multi-session play, a named Phase 2 follow-up ("walking across sessions")** (removed from F8 in round 4; none is
  needed by F0's single-session checks):
  - shared ship incarnations and registrar-lifetime identity across bound sessions, with placement ownership and stale
    registration rejection (finding r4-5). Consequence: two sessions placing the same ship each have their own copy;
    seat and flight keys are F9's per-session incarnation keys;
  - door and lift sharing between clients for mapped doors and lifts (N5b's registrar paths). Consequence: under the
    driver, another client neither sees nor drives this session's mapped doors and lifts through the registrar; the
    viewer and unmapped doors keep N5b's behaviour;
  - cross-session sample streams, registrar clocks and frame identities (findings r3-16, r4-6, r4-13). Consequence: a
    new session restarts its actor's ring; observers are in-session verification tools;
  - concurrent registrar callers' scratch in the byte metric beyond one session's (finding r4-17).
- Walker–walker contact, on-foot combat, armed stances, prone, swimming, zero-g traversal and EVA, mantling and ledges,
  sliding, fall damage.
- Walking on terrain or a city, hangar → body walking, the hangar's ship and personnel elevators, hangar doors in the
  rules; hangar-waypoint starts.
- Witnessing and server replay of walkers (Phase 3); cheat checks on `Place`.
- Ladder jump-off, slide and mid-ladder exit; the old runtime's Unreal re-placement of a blocked dismount; lift bends;
  carriage grids; the lift's `QueueWaitTime` batching and `IdlingPeriod` return.

## Design review

Section numbers in rows 1–4 refer to the brief as it stood in that round.

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f8-brief-terra1.md`) | 16 (11 P1, 5 P2) | Revised (r2). **1** the lift plan replaced by a discrete trapezoid with integer ramp and plateau ticks, `s(0) = 0`, `s(N) = L`, monotone, peak and acceleration bounds, C2 values and corner-case tests; legs are never interrupted (§6.3). **2** the Walking tick written step by step: `vel ← u + v_sup` always, the jump consumed by sequence in every case, no gravity on the takeoff tick, the witness tick by tick and a jump from a rising carriage (§4.3). **3** seats, doors and lifts keyed exactly by `(kind, ship, generation, ordinal)` (no hash, so no collisions), `UcGrantCommand`/`UcSeatSpec` v3.4, `retire_incarnation`, re-creation tests (§6.1). **4** no transition history: doors, lift holders and seats follow the registrar's latest state with history-free laws, lift legs are logged `UC_LIFT_GO` commands, walkers live only in their actor's session; skipped-read, delay, handoff and restore tests (§2.1, §6.1–6.4). **5** per-actor watermark retirement in id order, stopping at pending ids, one row per request, `UC_RETIRED` for holes, a stated retry guarantee, 384-row refusal, detach/reattach (§8.1). **6** fixed caps for actors, rows, leases, the seat catalog and the ring; incarnation reclamation; `bound_bytes` from caps; churn in the hour tests (§8.2–8.3, §11). **7** a walker-specific relocation: point velocity and support velocity carried, `angular` 0, facing re-projected, one checked increment for every frame change including `Place` and seats (§4.10, §5.2). **8** SeatPending until the incarnation, pose and relocation resolve, never bypassed; SeatHold for blocked exits (§6.4). **9** a 32-sample ring with `seq` and gaps, an observer reading it through delay channels, link history with velocity conversion at the older sample's tick, extrapolation and discontinuity rules; the F0 test through that path (§7.5–7.6). **10** every operand bounded (scales ≤ 1.0, speeds ≤ 100 m/s, ±2⁴⁰ saturation, lift and ladder operands), the dead-reckoning square < 2⁸⁸, sample velocity proved within `i32`, bound tests (§3.4, §10). **11** a BVH with linear memory replaces the grid; a refused carry stops the move; feature order, validity, ties and initial-overlap normals specified; an exact rational oracle with adversarial and N6 cases (§4.4–4.5). **12** extents kept in record order (crouch radius 0.37 m, wider than standing); both stance changes clearance-checked; a swept vertical adjustment with ceilings and overhangs (§3.1.2, §4.6–4.7). **13** the actor's stored `maxClimbAngle`; the ground step's order (probe, swept adjustment, support) and non-walkable, zero and tilted cases; multi-angle tests (§4.6, §4.8). **14** Unreal sends intents only: lift departures, ladder reach, lift path and seat-exit clearance are rules decisions; replay and presentation-independence tests (§6.1, §6.3–6.4, §11 PR 4). **15** a complete transition descriptor in `UcWalker`, with a sequence number, in every baseline (§6.6, §7.4). **16** door and lift state with their commands moved to PR 2 so its reachability test stands alone; PR 4 waits for F9's parts, with ownership of the keys stated; §12 gains a disposition column and §14 a test column covering every declared policy. Also renumbered after WP-F6 (kinds 7–8, commands 22–26, ABI v3.4, encoding 5, checkpoint v7, rules 5) |
| 2 | Terra (`out/review/f8-brief-terra2.md`) | 10 (4 P1, 6 P2) | Revised (r3). **1** no reconstruction is claimed: the latest registrar state applies when read; the guarantee is stated as replay exactness, a measured lag (p99 ≤ 1, max ≤ 6 ticks) and the listed consequences of a lag; tests compare a bound session with skipped and delayed reads against an unbound session fed the same system commands, and assert positions and modes (§6.1, §11). **2** flight control keyed by the pilot seat's incarnation (`ShipFlight`, kind 12), acquired, renewed, expired and released with it; the host's `UC_PILOT` read keyed; WP-F4's `pilot_floor` retired; re-creation tests with the pilot seat held (§6.1, §15). **3** transitions start only within `T_MAX` = 16 m per axis, seats resolve only within 4 m, ladder and seat offsets admitted ≤ 5 m; a per-tick bound table for every quantity the motor writes; boundary tests at `T_MAX` and `T_MAX + 1` (§3.4, §6.4, §6.6, §10.2). **4** the route walk-out is the Golem's (pilot seat → its own exit → the Lorville hangar), with a Golem reachability test and a PR 1 blocker report; the C2 stays for traversal automation (§5.3, §11). **5** overlap handled by a motion-independent overlap set: triangles intersected at a sweep's start are left out, so a walker is never stranded (it may pass through them, declared); tests with an intersecting axis and inside a door slab (§4.5). **6** support velocity is the support point's velocity carried into the walker's frame through the member's links, for every member; ground-stop riders on translating and yawing ships, exterior riders (§4.6). **7** the sample cursor is `(generation, seq u64)` with defined gap rules across re-creation, tested with a slow observer (§7.5–7.6). **8** `animationTravelDistance` in `[0.1, 100]` rungs and the metres per rung in `[10 µm, 2 m]`, the climb targets ≤ 100 m/s, zero and boundary tests; a divisor sweep lists every divisor's lower bound (§3.4, §10.2). **9** `bound_bytes` derived in code from the containers (B-tree node bound, reserved buffers, the channel) under tighter caps (1,024 actors, 128 rows each), and pinned by counting-allocator tests at the caps and through the hour test (§8.2–8.3). **10** the lift's queue, doors, gateway, departure and dwell, door sensors, ladder auto-mount and seat timing move into the rules; Unreal sends intents only (lift calls on the button press, use-key seat claims and releases); the independence test runs scripted tick-stamped intents through the live path at 60 and 30 fps, with presentation collision and checks disabled and clips slowed, comparing state hashes (§6.1–6.5, §9.3–9.4, §11 PR 4). Sweeps: every ship resource incarnation-keyed (published records carry the generation); velocities and support data stated in their frames; per-tick bounds tabled; divisors bounded; Unreal decisions removed (sensors, lift state machine, auto-mount, seat timing, fall recovery, spawn positions) |
| 3 | Astra (`out/review/f8-brief-astra3.md`) | 21 (9 P1, 12 P2) | Revised (r4). **1** a call for the current stop while Idle opens the doors; the game retains a press until its grant is published and sends it once; cold-start test through walking in (§6.3, §9.3). **2** WP-P5's ground contact kept in the rules: the carriage box cast against the parent's geometry at a downward departure, `to_offset` and `at_offset` stored, the return planned from the contact; tests on the landed C2 (§6.3). **3** environment `interior` grids from F3's extractor; `environment_frames` gives `c2_hangar`'s hangar its grid; asserted on the prepared bundle (§3.2, §3.4). **4** planar features tested on both sides, with the in-plane hexagon when the axis lies in the triangle's plane; the oracle brackets the minimum first; a pinned wall-interior hit (§4.5). **5** a ship skipped only by its full contact reach (both aperture endpoints, carriage travel); BVHs with both aperture endpoints and per-carriage translated trees; the complete contact query against brute force on the open ramp and at the ground stop (§4.4–4.5). **6** ladder dismounts composed with the climbing pose, the foot variant by the loop's phase, the six top clips extracted and published as `variant`, both C2 variants tested on the top deck (§6.5). **7** a commands-by-mode table: F1's thrust, reframe and test seat refused for walkers, `Place` refused under a seat grant; tested bound, unbound and after restore (§2.3). **8** live incarnations registered at placement; retirement a flag on each row that never fails, so `Destroy` never depends on registrar capacity; retired rows accept only release and expiry; capacity and late-renewal tests (§6.1, §8). **9** old calls and records unchanged; strided keyed calls and records added (`uc_registrar_ship_seats`, `uc_grant_submit_keyed`, `uc_grant_read_keyed`); a compiled v3.3 caller test (§6.1). **10** `remount` and `transition_seq` kept in state, expired input cleared, restore invariants per lift phase and for ladder braking; restore declared offline only; mid-state round trips (§2.2, §2.4). **11** every ladder field the runtime reads (`autoMountable`, `radiusOffset`, remount delays, angles ≤ 0 disabled), the zero-speed climb loop stored as its rise, climb interval and mount heights admitted, the nearest eligible ladder (§3.2–3.4, §6.5). **12** the skin backed off along the normal's projection with a stated clearance; one probe interval per tick; a step committed only with support at the committed feet, an obstructed step-up undone; tests for grazing, fast falls and low ceilings (§4.5–4.6). **13** entry and exit both tested on the ship's capsule at the same feet point; composition with F5's crossings stated; rolled-ship tests (§5.2). **14** aperture and lift rows reserved at ship `Create`, so autonomous changes never lack one; publication and checkpoint maxima from the reserve (§2.4). **15** `Δ`-based application lag (one tick without skips), superseded revisions counted, system commands ingested from the corpus through the system path; zero skips asserted, not zero lag (§6.1, §11). **16** samples carry a registrar stream, the registrar tick and frames by identity; the cursor is `(stream, generation, seq)`; fresh-session and creation-order tests (§7.5–7.6). **17** a sample on every support snap and the pre-step sample, so a step lies in one Hermite segment; scored at every display tick (§7.5, §11). **18** a prepared start: `player.start_ref` resolved at prep by `scenario-start` into `player_start`; cold start on both scenarios without an Unreal query (§9.2). **19** door access uses registry facts and canonical membership; an occupied doorway defers the close in the rules; boundary amended; policy test through the real path (§6.1–6.2, §11). **20** the metric defined as requested bytes, retained and peak (scratch included), derived from the containers, measured by allocator tests including simultaneous expiry at full occupancy; no allocator ceiling claimed (§8.2). **21** `UC_CAP_WALK` in PR 2 and `UC_CAP_WALK_GRANTS` in PR 3, final layouts reserved in PR 2, tests in the PR that promises (§7, §11). Sweeps: autonomous changes (sensors, lift phases, crossings, ground contact) checked against the reserve and restore; state needed after restore stored; no existing array or call changed; replay outcomes independent of registrar capacity and Unreal observations; proofs in one frame (membership on the ship's capsule, dead reckoning within a frame). No scope moved to a follow-up package |
| 4 | Astra (`out/review/f8-brief-astra4.md`) | 20 (7 P1, 13 P2) | Revised (r5), **reducing surface**: Phase 1 is one session (§2.1); multi-session scope moved to the Phase 2 follow-up "walking across sessions" (§16): shared incarnations and registrar identity, door and lift sharing, cross-session streams and clocks, concurrent catalog scratch. Removed with it: registrar keys, catalogs and keyed calls of F8's own (seats and flight control use F9's, WP-F1 §6), `UC_APERTURE` and `UC_LIFT_HOLDER` (doors and lifts are session commands, `UC_DOOR` and `UC_LIFT_CALL`), the lag metric and clock offset, sample streams and frame identities, tagged receipts, the waypoint start; commands are now 22–25. **1** no lift grant under the driver; one open operation for a current-stop call and an arrival; cold-start test (§6.3, §9.3). **2** the step limit on the probe's actual contact point, contact groups walkable independently of triangle order; tests from both orders and four offsets (§4.6). **3** every sample trigger evaluated each tick, the pre-step sample even when a scheduled send is due; the sprint reversal pinned at the three send phases (§7.5, §11). **4** mapped doors leave the registrar under the driver: no post-grant correction, cargo relock as explicit `UC_DOOR` intents, the rules defer closes; command-log comparison with a failed clip and a cargo cycle (§6.2, §9.3, §11). **5** removed to Phase 2 (§16). **6** removed with the clock offset (§6.1, §16). **7** per-axis `i128` rejection before every squared distance; extreme-position test (§4.4, §10.2). **8** system commands emit the ordinary command event, one per entity per tick, so F6's bound of 196,992 holds unchanged; its derivation text amended; watermark test (§6.1). **9** cylinders and spheres by closest approach with exact 256-bit decisions in a 10⁻⁶ mm band; the long grazing miss and hit pinned (§4.5). **10** doors settled from tick 0; a close checked for occupancy when decided, at stage 1 and stage 6 (§6.2). **11** a committed destination from Closing, zero-travel arrival, settling of zero-duration phases within the tick, restore rules per phase (§6.3). **12** the runtime's order adopted (dismount tried at the advanced height, then the ceiling); only the left-foot right exit is reachable on the C2, both compositions on fixtures (§6.5). **13** single session: frame ids are never reused, `seq` continues across walker generations (§7.5). **14** `UC_CLAIM`/`UC_RELEASE` keep `trusted_ok`; no tagged results (§2.3). **15** support cleared at every relocation and re-probed at `f₀` on a rollback (§4.6, §5.2). **16** the prepared start moves to PR 2 with the probe, a seat's exit end only, millimetre-quantised and clearance-checked; mode restore tests in the PR that adds the mode (§9.2, §11). **17** catalog batches capped at 256 before allocation; one operation at a time; hour-run cap assertions and post-reclamation baselines (§8.2, §11). **18** a wire grammar with presence tags fixed by the mode, the stance mapping, `u64` counters with checked exhaustion, golden bytes at the last values (§2.2). **19** a pilot's demand acts only while its walker is Seated in a pilot seat (amends WP-F4 §3) (§6.4). **20** `airControl` and `airResistance` admitted only at 0, `groundContactEps` carried unused, spherical environment grids refused (§3.1–3.2, §14) |
| 5 | Astra (`out/review/f8-brief-astra5.md`) | 20 (6 P1, 14 P2) | Revised (r6), **restructured**: five rounds (16, 10, 21, 20, 20 findings) re-checked four coupled PRs each time without converging, so the brief now designs only PRs 1–2 (Part A, §1–§14) and fixes PRs 3–4's scope as requirements, settled decisions, reserved interfaces and open items (Part B, §15–§17), designed and reviewed before PR 3, after the precedent of WP-F6's PR 3 and WP-F4's PR 2. Part A depends on nothing only Part B defines: walkers are always Walking in PR 2; command 23, action `MountLadder`, modes 1–5, the encoding's Part B tags, `UcWalker` bytes 68–175, `UcStatus.registrar_skips`, `UC_CAP_WALK_GRANTS` and rounding rows F8-14–16 and F8-18 are reserved (§15.2). F0's exit items are mapped to the part that delivers them; the check is met when Part B is done. Astra confirmed F8's numbering against F6 at `39f0762`. **Answered in Part A:** **1** `UC_DOOR_ORDER` (24) and `UC_LIFT_CALL` (25) have one subject, the ship incarnation, which is also the lane; the actor rides in the payload and is checked in a bound session as `UC_DEMAND`'s pilot; the registrar's `UC_DOOR` (2) keeps its meaning; recovery by lane receipt or publication, a different-id ship and a delayed order across re-creation tested (§7.3). **2** sparse aperture and lift entries carry their ordinal, strictly increasing, with canonical omission of initial rows; a golden pair differing only in the opened aperture, restored and queried through each doorway (§2.4). **3** the ground probe is a multi-hit query whose refused groups (too high, non-walkable, not crossed) are passed over, so the lower support survives; an airborne walker lands only on a plane its feet crossed this tick, within 1 mm; the 591 mm tread held 120 ticks at four offsets, and a jump beside a 1.1 m box (§4.6). **4** cylinder and sphere operands formed exactly before conversion; in the 10⁻⁶ mm band the hit time is a certified entry on a 2⁻⁴⁰ grid (F8-19); the oracle decides by exact KKT minimisation, so tangents at any rational `t` are exact; both witnesses pinned on both targets (§4.5). **6** lift-bound apertures take an authoritative lift target (`target`), applied with occupancy deferral inside the lift's settling, before its departure check reads it; reopening a deferred close keeps the collision open; an initially open gate, a zero-duration gateway and a walker in the gate tested (§6.2–6.3). **7** the support revalidated at the tick's start; the grounded law subtracts the stored support velocity and adds tick `k`'s, so riders and jumps follow an accelerating carriage; support loss and `g_z ≥ 0` select the airborne law (§4.3). **8** the feet go to the support plane's height at the committed feet, clamped to the contact point and the span, with the step limit kept on the contact point; one rollback probe with a blocked outcome (`walk_blocked`) (§4.6). **9** locality rejection of every member, mandatory environments included, for every query shape, in `i128`, before narrowing; a walker at its own environment's extreme tested (§4.4). **10** entry is axis containment in the closed grid; exit is containment false and axis-to-grid distance `> r`; tests at 0, `r/2`, `r`, `r + 1 s-unit` from both memberships (§5.2). **12** every Part A timer stored as start and duration and compared by elapsed ticks (`UcLiftState` publishes start and duration); a checkpoint near `u64::MAX` stepped to the last tick (§6.4). **14 (lift half)** `QueueWaitTime` and `IdlingPeriod` added to §3.2's lift fields. **Moved to Part B's open items (§17):** 5, 7 (seat and transition part), 11, 12 (remount and transition timers), 13, 14 (ladder half), 15, 16, 17, 18, 19, 20. **Sweep** of Part A: identity in encodings (the support named by section kind and owner, ordinal-keyed sparse rows, one command subject); lower states kept (the probe's pass-over, the blocked outcome keeps its support); an exact fallback for every pinned binary64 boundary (walkability, start classes and the touching sign, grid containment and distance, occupancy and clearance, the airborne crossing; §9.3); locality before every narrowing subtraction (crossing entry tests in the parent frame first); timers instead of sums (input latches, sensor windows, door clips, lift phases) |
| 6 | Astra (`out/review/f8-brief-astra6.md`) | 15 (5 P1, 10 P2) | Revised (r7). Astra accepted the Part A/B split and PR 4's dependency on F9, confirmed the numbering against F6 at `f4d560c`, and found round 5's resolutions holding. **1** PR 1 amends the three F10 contracts — prep merges a bundle for every scenario, `scenario-verify` requires a bundle and a world only when defined and accepts environment inputs of `environment` + `interior`, session admission accepts an `interior` keyed to an environment — and accepts `c2_hangar`, `golem_showcase` and `phase1_route` through normal prep, the deep check, `scenario-verify` and a session opened on the recorded artifact, which PR 2's real-pack tests load (§3.5, §14). **2** the support names its endpoint (rest or open triangles); an endpoint change invalidates it at revalidation; objects without open triangles keep the rest-geometry fallback; restore accepts a support whose endpoint is no longer in force, so the stage-5/stage-6 tick checkpoints (§2.2, §2.4, §4.3). **3** the clip-age invariant applies only while a clip is timing (not deferred); held-gate round trips (§6.2). **4** the airborne ground step runs whatever `vel_z`; the crossing compares the feet with the support's plane at its start-of-tick and end-of-tick poses (`h₀ ≥ −τ`, `h₁ ≤ 0`, `h₁ ≤ h₀`); rising and descending supports tested after membership changes (§4.3, §4.6, §5.2). **5** one `I512` type for exact predicates with every operand width proved from admission and locality (walkability `< 2³⁸⁸`); review r6's 267-bit case pinned on both targets (§4.6, §9.3). **6** objects partitioned by carriage ownership before aperture endpoints enter a tree (no ghost gate); sensors located by their own reach; brute-force checks through the vacated gate and for an outlying sensor (§4.4–4.5). **7** coplanarity by the exact sign of `u · n`; cylinders hit only when their entry root lies in their valid interval (`q(0) ≤ r²` goes to the end sphere); skew-line forms for the exact decision; the oracle takes the earliest minimiser; a face-grazing interval case (§4.5). **8** restore recomputes the aperture and lift reserves from content and enforces the PR 2 walker invariants (`pose_epoch = 1`, `angular = 0`, `orientation` from `facing`) (§2.4). **9** F5's and F6's exclusions kept (Transit, settled, `OutOfRange`, the latter also skipping F8's crossing); walker crossings after every F5/F6 stage-6 step, seeing the post-arrival tree; F8's interior steps run for every live ship (§4.1, §5.2). **10** the probe starts 1 mm above the step limit, so a tread exactly at it is met at `t > 0`, with `t = 0` contacts shown to be always refused; spreads admitted from 20 mm (§3.4, §4.6). **11** settling bounded by `6 (q + 1) ≤ 36` steps; the carriage's signed displacement from the offsets before and after settling, so the arrival tick moves its final step; a jump on the final moving tick (§6.3, §7.4). **12** the stale-epoch measure taken at each command's execution in log order, with an applied `Place` and an applied input on a crossing tick pinned (§5.4). **13** the guarantee stated: exact outcomes only by F1's one-outstanding-request lane receipt, otherwise reconciliation with current state; two histories with one final publication and different receipts tested (§7.3). **14** `|v_des| ≤ s (1 + 10⁻⁶)` registered; `k_i = 0` keeps the relative velocity; the three-tick check scoped to `k_i ≥ 47.1/s` (§4.2–4.3, §9.1, §10). **15** B4 restores the hour proof's workload (216,000 ticks, retirement and retries at the boundaries, reattachment, incarnation churn, samples every tick, retained and peak bytes at every tick, the reference registrar) and B5 the in-game hour run's (§16). **Sweep** of Part A: operand widths proved for every exact comparison (§9.3); invariants checked on held and deferred paths (deferred doors, blocked lifts, sensor windows, interior steps never paused); identity keys completed (the support's endpoint, contact ordering by endpoint, occupancy against walkers as the log left them); no stage rule overrides F5's or F6's exclusions |
| 7 | Astra (`out/review/f8-brief-astra7.md`) | 15 (6 P1, 9 P2) | Revised (r8). Astra confirmed the numbering against F6 at `fb72c9e`, round 6's resolutions and Part B's reservations and requirements. **1** §3.5 lists every reader of the prepared record and bundle and amends each: the writer records the actor pack and merges a bundle for every scenario; the game's `FUCPrepared::Problem` drops `Bundle.IsSet() == bWorld` and expects `[world] + environments + vehicles + actor`; the deep check; `scenario-verify` reads the world section only with a world; `check_bundle` and session admission; the shallow, deep and session-open checks run on the same recorded bundle (§3.5, §10, §14). **2** `player.start_seat` belongs to the primary vehicle (`vehicles[0]`, the pilot placement's vehicle where there are placements); `player_start` carries `vehicle_index` 0; prep grounds against the vehicle's own section; resolution to the spawned incarnation is PR 4's, tested on the C2 and the route Golem (§8, §16 B5). **3** the entry root's membership in the closed `[0, 1]` is certified exactly within 2⁻³⁰ of either end (`q(1) ≤ r²` or `t*_c ≤ 1`), for every feature; review r7's `t = 1` hit and its one-s-unit-short miss pinned (§4.5). **4** a cylinder root's membership in its axial interval is decided exactly against the rational interval ends before the time is quantised; review r7's tangent at `x = −1/3` s-unit pinned in the oracle's cases (§4.5, §9.3). **5** the step limit measures the climb from the starting feet transported with their valid support, so a rider on an admitted 40 m/s (or 100 m/s) carriage stays grounded and a real 591 mm tread on it is still refused (§4.3, §4.6). **6** the carriage's signed displacement is stored in the lift row (`disp`), restore-validated (exact in Moving, sign and step bound otherwise) and published as `UcLiftState.vel`; pre- and post-restore publications compared on descent and arrival with zero-duration Opening and Dwell (§6.3, §7.4). **7** departure requires each gate and landing door to have finished its own closing clip, timed from when it actually began closing (after a deferral, the clearing tick); first permitted departure checked live and after restore (§6.3). **8** a crossing candidate must face up at both poses (`n · z₀ > 0`, `n · z₁ > 0`), checked before any division; a deck rotating through vertical pinned (§4.6, §9.3). **9** crossing eligibility per triangle; the support is the passing triangle least by `(member, object, endpoint, triangle)`; coincident supports with different velocities tested in both ordinal orders (§4.6). **10** support motion is a pose transport of the deck point under the feet from the support's start pose to its end pose, rotation included; the velocity inherited on release is that tick's displacement; a full rotation returns to the deck point (§4.3, §4.6). **11** departure keeps `SweepLiftLeg`'s shaft check: every non-lift door whose origin (new in §3.2) lies in the leg's path box and outside the carriage must be open with its clip finished (§3.2, §6.3). **12** within one lift, gate, landing doors and gateways are pairwise disjoint, refused at admission with lift, stop and aperture named (§3.4). **13** every `interior` position, sensor corners included, within ±2³¹ mm before any reach is built; the boundary and first refusal tested (§3.4, §9.3). **14** `UcLiftState` and `UcAperture` carry `u64` generations at F1's wire width, offsets re-laid, sizes kept (§7.4). **15** a test-only `project_v4` verifies the F8 rows are the created ones before removing them, `NEW_IN_F8` and an exact `CHANGED_BY_F8` classify the cases, and F6's merged run is frozen and compared under both models (§10, §14). **Sweep** of Part A: every reader and verifier of the record and bundle in the game and in Rust (§3.5's list); per-tick displacements that used an instantaneous velocity now transport poses (support transport, start-plane heights, the step reference); publication fields derived from overwritten state now stored (`disp`) or stated as pure functions of the settled row; ABI widths checked against F1 (generations `u64` in every record, Part B's reserved seat generation included) |
