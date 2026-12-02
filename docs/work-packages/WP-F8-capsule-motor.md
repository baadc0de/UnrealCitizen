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
  body it stands in;
- **frame membership** for walkers: ship ↔ hangar by the ship's physics-grid volume, with gravity from F5's
  environment sample and a ship's own grid;
- **traversal** in the rules: doors (pack apertures and their sensors), the C2's lift (its queue, doors and motion),
  seats and ladders. Exclusive actions stay registrar grants, which the rules take as the registrar's **latest
  state** with a stated lag guarantee; Unreal sends intents only, and every timing and geometry decision that changes
  canonical state is the rules';
- **walking samples** with velocity, at a re-set rate, through a bounded per-actor ring in the registrar, and the
  registrar's retention bounded with fixed caps;
- **Unreal**: first person presents the canonical walker; CharacterMovement no longer moves the player in the game.

**Acceptance (F0, row F8).** "Lift, ladder, door and seat automation green; ship → hangar frame switch with zero
stale-epoch applications; observer within 50 mm; registrar memory bounded over an hour." §11 turns each into a
measured check, run through the paths the game uses.

**Dependencies.**
- **F1** (merged).
- **F6's numbering.** WP-F6 (`wp/F6-quantum`, in review) lands first and takes pack section kind 6, command 21, event
  codes 64–71, ABI v3.3 (`UC_CAP_QUANTUM` = 32,768, `UcBuffers` and `UcPublication` 136 bytes), registry encoding 4,
  checkpoint v6 and `RULES_VERSION` 4 (WP-F6 §8, §13). F8 takes the next free numbers: kinds **7** (`actor`) and **8**
  (`interior`), commands **22–26**, no events (codes from 72 stay free), **ABI v3.4** (`UC_CAP_WALK` = 65,536),
  registry encoding **5**, checkpoint **v7** (`UCN1CP07`), `RULES_VERSION` **5**. If F6's numbers change before it
  merges, F8 takes the next free ones after F6's final values, in the same order.
- **F9** for PR 4 only (§9.1): the game's session loads the scenario bundle and places ships by `Create` with their
  identity. PR 4 starts after those parts of F9 have merged.

**Sources.**
- The code at `b3f1d64` (§1). WP-N4, WP-N5 and WP-N6 verification records; WP-P5 (lifts), WP-P6 (seats, ladders),
  WP-F1, WP-F4, WP-F5 and WP-F6 briefs.
- **DataCore, LIVE `4.10.201.48085`**: `EntityClassDefinition.Player` (`5287b146-fa24-49b8-8126-326164217c4f`) and the
  records it references (§3.1), read with `scviewer record` and `starbreaker dcb extract`. The player class is not
  gendered; `Player_Human_Male_Generic` and `Player_Human_Female_Generic` are AI classes with other values and are not
  used.
- **The client**, cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>`, for which fields it reads and where they go.
  The client's living-entity step (how those fields act per frame) has no strings and was **not** traced. Where F8
  needs a law the data names but does not define, it says so and declares one (§14). Every value comes from data; F8
  reads no client constant and no console variable.

**Provenance labels.** **Sourced**: the value is data and its role is the client's, cited. **Read**: the value is data
and its role is the existing Unreal implementation's reading (WP-P5, WP-P6), not verified against the client.
**Declared**: F8 chose it; §14 gives its trigger, consequence and test, §12 its register row.

## Deliverables, in order

Each PR builds, has its own exit and does not need a later PR's code. Unbound sessions (corpus, offline) accept every
command of §7 from their caller, so PRs 2 and 3 are tested without the registrar paths of PRs 3 and 4.

1. **PR 1 — data.** Section kinds 7 `actor` and 8 `interior` (§3): the player's stances, speeds, inertia, slopes and
   jump; a ship's grid gravity, door timings, lifts (with their doors), ladders and seat exits. Writers, prep,
   `scenario-verify`, requirements, the archive test. Exit: §11 PR 1.
2. **PR 2 — the motor and the ship states.** The walker kind, state, encoding and restore; input; the motion law;
   the broad and narrow phase; ground, steps, slopes, jump, stances; gravity in ship frames; membership crossings;
   `Place`; the ship's aperture and lift states with their commands (`UC_APERTURE`, `UC_LIFT_HOLDER`, `UC_LIFT_CALL`), the lift's phase machine and door sensors
   accepted from callers of unbound sessions; ABI v3.4 for these; the corpus; determinism; cost; reachability on the
   real C2 with scripted door and lift states (§2, §4, §5, §6.2, §6.3, §7.1–7.4). Exit: §11 PR 2.
3. **PR 3 — traversal and the registrar.** Transitions; seats (`UC_SEATING`); ladders; the registrar's
   incarnation-keyed resources; the host's complete-state reads and system commands; walking samples and the ring;
   bounded retention; the Rust observer (§6.1, §6.4–6.6, §7.5–7.6, §8). Exit: §11 PR 3.
4. **PR 4 — Unreal.** The walker driver behind an SCBridge extension point, first-person presentation, lifts, ladders,
   seats and doors under the driver, the grant subsystem, the automation, the frame-switch, observer, replay and
   one-hour runs, and `viewer/verification/WP-F8.md` (§9, §11). Exit: F0's check, §11 PR 4.

Each PR updates the documents whose contract it changes (§15) and the register rows it brings in (§12).

## 1. What exists (from the code)

- **Bodies are points.** `Kind::Body` (`registry.rs`) is "a point entity for walkers and props until F8" (WP-F1 §1).
  `Rules::step` (`lib.rs`) moves every entity by its velocity; only ships get a model step and contact. Bodies get
  F5's environment sample at stage 2 and ignore it (WP-F5 §3.1).
- **The capsule.** `contact.rs` has `Shape::Capsule { radius, half_segment }` (upright along the local +Z), a swept
  capsule found by two 56-step bisections in `f64` (`capsule`), `walk()` (sweep `Deck`, and `Hull` only when the
  start's axis is outside the vehicle's `Grid` volume), and `in_grid`. Its public `Hit` rounds the distance to whole
  millimetres. The contact gate (WP-N6) uses them; nothing in a tick does. Each sweep scans every object and triangle
  with an AABB cull: the C2 pack has 60,381 triangles.
- **Ship contact.** `hull.rs` (WP-F4 PR 2) resolves a ship's hull box against its content frame's environment, with
  apertures at their pack's initial state, without a broad phase (WP-F4 §6 left it to F7, which has not landed).
- **Gravity.** F5's walk (`World::walk`) considers content frames only. A ship frame has no grid rule, so an entity
  inside a ship takes its parent's gravity, rotated in: in deep space, zero.
- **Relocation.** `World::relocate` carries position, velocity, orientation and angular velocity link by link and
  increments the membership epoch (checked), refusing untouched on any denial.
- **Seats in the rules.** The ship's test seat (`Op::Claim`, `Op::Release`) is F1's arbitration fixture; the real
  seat authority is the registrar (WP-N5).
- **The registrar** (`ucsim/src/registrar.rs`, `uc-rules/src/grants.rs`) keeps every admission (`State::admitted`)
  and every terminal (`Grants::outcomes`) for its lifetime, and a lease row for every resource ever touched. Walking
  samples are registrar requests (`Resource::Pose`, `Action::Use(x_mm)`) at 20 Hz. The N1 gate run held 6,376–7,237
  requests; one hour of walking adds 72,000 per actor. Seat, door and lift keys are derived in the game from the ship
  id without its generation, so a re-created ship could inherit them (the F1 brief §6 gives the fix to F9).
- **Trusted input.** A bound session refuses `UC_PILOT` from callers; the host submits the registrar's latest
  FlightControl state itself as a system command, applied only when its epoch advances (WP-F4 §3, `host.rs:268-301`).
  Because only the latest `(holder, epoch)` matters, a skipped read loses nothing.
- **Session lanes** keep one high-water mark per lane (`host.rs:43-49`): bounded per lane.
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

## 2. The walker in the canonical state

### 2.1 Kind, identity and authority

- **`Kind::Walker` = 3** (ship 1, body 2). A walker's `content` is the ordinal of its `actor` section among the
  bundle's actor sections (zero-based).
- A walker's persistent id is its actor's id (`UcConfig.actor` in a bound session): one walker per actor.
- **A walker is stepped only in its actor's own session** (Phase 1). Other sessions hold no entity for it; they observe
  its samples (§7.5). So seat, ladder and walking outcomes need to agree only between that session and a replay of its
  log, never between sessions.
- Body entities keep F1's point behaviour. A walker is not a test-seat holder (`seat()` denies it).

### 2.2 The walker part

Present exactly when `kind` is `Walker`. The entity's own fields: `frame`, `membership`, `pos` (the **feet**: the point
on the capsule's axis at ground level, s-units), `vel` (v-units, frame-relative, the support's velocity included),
`orientation` (the yaw quaternion of `facing` about the frame's +Z, F8-3), `angular` (always zero, §5.2).

| Field | Type | Meaning |
|---|---|---|
| `mode` | `u32` | 0 Walking, 1 Ladder, 2 Transition, 3 Seated, 4 SeatPending, 5 SeatHold |
| `stance` | `u32` | 0 Stand, 1 Crouch |
| `facing` | `u32` | yaw in µdeg, `[0, 360,000,000)`, from the frame's +X toward +Y |
| `grounded` | `u32` | 0 airborne, 1 grounded |
| `support` | `(u64 owner, u32 generation, u32 object, u32 triangle)` | when grounded: the support's owner (a ship incarnation, or zero for a content frame's environment), object and triangle; zeros otherwise |
| `support_vel` | `[i64; 3]` | when grounded: the support's velocity, v-units, in the walker's frame |
| `pose_epoch` | `u64` | the registrar's pose epoch for this actor (§6.4); 1 at creation |
| `input` | latched `UC_WALK` or none | move, gait, facing, crouch, jump sequence; its `(frame, membership, pose_epoch)`; its expiry tick (§7.2) |
| `jump_seq` | `u32` | the last consumed jump sequence |
| `discontinuity` | `u32` | incremented by `Place` (§4.10); observers never interpolate across it |
| `ladder` | `(u32 ladder, i64 h, i64 rate)` | in Ladder mode: the ladder (in the interior section of the walker's ship), the height (s-units), the rate (v-units) |
| `transition` | §6.6 | in Transition mode: its descriptor |
| `seat` | `(u64 ship, u32 generation, u32 pose)` | in SeatPending, Transition to a seat, Seated and SeatHold: the seat |

### 2.3 Frames

A walker lives in one frame: a ship frame (aboard), a content frame, or the root. Frames carry their children with no
inertial terms (WP-F4 §2, WP-F5 §2.3). A walker changes frame only through the **walker relocation** of §5.2, used by
membership crossings, seats and `Place`; F5's body crossings also use it for walkers.

### 2.4 Encoding, limits and restore

- **Registry encoding version 5** (4 is F6's), checkpoint **v7** (`UCN1CP07`), `RULES_VERSION` 5. A walker row is the
  common entity fields, then the walker part in §2.2's order (the transition descriptor in §6.6's order, present only
  in Transition mode). A ship row gains, after F6's quantum state, its aperture states and lift states (§6.2, §6.3),
  **sparse**: a `u32` count and the entries differing from their initial state, in ordinal order.
- **Session limits** (new `limits` rows): 65,536 non-initial aperture states and 4,096 non-initial lift states per
  session. A command that would exceed one is `DENIED` (Declared; the route uses about 50 and 2).
- The golden encoding test gains a walker in each mode, a ship with two apertures and a lift mid-leg, written from this
  specification. `UC_CHECKPOINT_MAX_BYTES` is re-derived with the walker part on every live entity (largest form, the
  transition descriptor) and the two limits, and published.
- **Restore validates** every field: the mode and stance codes; `facing < 360,000,000` and `orientation` equal to its
  quaternion (F8-3); `angular` zero; `|vel|` and `|support_vel|` within ±2⁴⁰ per axis; a support only when grounded;
  a latched input within §7.2's ranges and `expires` within `[K, K + 60]`; a ladder that exists, `h` within its clamp,
  `|rate|` within its target; a transition descriptor within §6.6's bounds whose start tick ≤ K < its end; a seat whose
  incarnation is live with that `Seat` pose (SeatPending excepted); aperture states within §6's ranges (sensor timers ≤ their delay); lift states within §6.3's (phase code, `until` ≥ K
for timed phases, the queue's distinct stops, a leg only when Moving), lift
  legs whose plan recomputes (§6.3) with `start ≤ K`. Malformed-checkpoint tests change each field by one unit.

## 3. Data (PR 1): the `actor` and `interior` sections

Two new kinds, each schema 1. Every value is a DataCore field or the decomposed package's, converted once (F8-1); the
writer never branches on an asset name and finds roles by component or record type.

### 3.1 `actor` (kind 7): the player

Section id: the entity class name given to the writer (`Player`).

| Field | Source (LIVE 4.10.2) | Player value (record order) | Stored |
|---|---|---|---|
| stance rows | `SActorComponentParams.stancesDataRecord` → `ActorStanceConfig.ActorStanceConfig` (`49bb7208-…`), `stanceDimensions[]`, first matching row (§3.1.1) | Stand: `Stand_NoWeapon` (`e18854d2-…`); StandArmed: `Stand_Weapon_Relaxed` (`7dc2f78d-…`); Crouch: `Crouch` (`c1d8b755-…`); Ladder: `Ladder` (`60112033-…`); Seated: `Seated` (`b90b070f-…`) | row GUIDs |
| per stance: `size`, `heightCollider`, `groundContactEps`, `groundTraceSpreadSizes`, `capsuleAxis`, `pivot`, `viewOffset` | `ActorStanceDimensions` (layout `StarCitizen.exe 4.10.201.48085 sub_142f32530`) | Stand: (0.36, 0.36, 0.15), 1.1, 0.01, (0.25, 0.25), (0, 0, 1), (0, 0, 0), (0, 0.15, 1.69). Crouch: (0.37, 0.41, 0.05), 0.77, 0.01, (0.25, 0.25), (0, 0, 1), (0.1, 0.15, 0), (0, 0.35, 1.0). StandArmed: (0.36, 0.36, 0.15), 1.05. Ladder: (0.39, 0.41, 0.15), 1.05. Seated: (0.33, 0.33, 0.15), 1.2 | µm. **`size` and `groundTraceSpreadSizes` keep record component order** (they are extents, not positions); `capsuleAxis`, `pivot` and `viewOffset` are positions and go to the pack basis (record `(x, y, z)` → `(y, x, z)`, F2's convention) |
| per stance: `walkSlowSpeed`, `walkMidSpeed`, `walkFastSpeed`, `runSlowSpeed`, `runFastSpeed`, `sprintSpeed`, `defaultSpeed` | `stanceSpeeds[]`, first matching row (layout `sub_142f32870`) | Stand: `Stand_NoWeapon` (`754c284f-…`) 0.9, 1.4, 2.25, 3.4, 5.58, 7.2, 3.4 m/s. Crouch: `Crouch` (`242e7494-…`) 0.9, 2.1, 2.3, 0, 2.3, 0, 2.3 | µm/s |
| per stance: `strafeSpeedScale`, `strafeForwardSpeedScale`, `backwardSpeedScale`, `groundSlopeSpeedScale` | `ActorMovementModifiers.PlayerMovementModifiers` (`ebb58d66-…`), `baseModifiers.standing` / `.crouched` | standing 0.75, 0.75, 0.75, 0; crouched 0.7, 1.0, 0.7, 0 | ppm |
| `inertia`, `inertiaAccel` | `Player`'s `SEntityActorPhysicsControllerParams` (`physType`); copied to the physics engine's inertia slots by `sub_145b7d3b0` | 50, 50 per second | ppm of 1/s |
| `airControl`, `airResistance` | same; `sub_145b7d3b0` | 0, 0 | ppm |
| `maxClimbAngle`, `minFallAngle`, `minSlideAngle` | same; `sub_145b7d3b0` | 50°, 50°, 75° | µdeg |
| `Mass`, `maxVelGround`, `timeImpulseRecover` | same (`maxVelGround` is not passed on by `sub_145b7d3b0`) | 110 kg, 32 m/s, 1 s | carried, unused (§14) |
| `jumpHeight`, `useJump` | `JumpFallLandParams.ActorJumpFallLandPlayerParams` (`99e2b0d4-…`) | 0.5 m, true | µm, flag |
| default gait | `LocalPlayerSpeedThrottleComponent.PlayerSpeedThrottle` (`f2cdffc4-…`) `params.defaultSpeed` | `FastRun` | gait code (§4.2) |

#### 3.1.1 Stance selection

The client takes the first stance row whose `filterBy…` fields match the actor's state (list order is
specific-first). The writer evaluates the filters for five fixed states and stores the selected row with each: Stand
`{StanceState Stand, PoseState NoWeapon}`, StandArmed `{StanceState Stand, PoseState Weapon, AimStanceState Relaxed}`,
Crouch `{StanceState Crouch, PoseState NoWeapon}`, Ladder `{State Ladder}`, Seated `{StanceState Seated}`; every other
filter `Any`, `CharacterType` the player. A state that matches no row, or an unknown filter field, is an extraction
error. **The rules use Stand, Crouch, Ladder and Seated**; StandArmed is extracted so that owner question 2 (§13)
changes no format (Declared: the walker is unarmed in Phase 1).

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
- `viewOffset` gives the eye (presentation only, §9.2).

### 3.2 `interior` (kind 8): a ship's walkable interior

Section id: the vehicle's, beside its `vehicle`, `flight` and `quantum` sections; one for every vehicle (empty lists
where a ship has none). Object, aperture and pose references are ordinals into the same id's `vehicle` section,
checked at decode.

| Part | Fields | Source |
|---|---|---|
| grid | gravity (µm/s², pack basis), `inherit` flag | `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`; read by the client's grid code, `sub_142785270`, `sub_142987550`). C2 (0, 0, −9.81) m/s², not inheriting |
| apertures | per aperture of the vehicle section: `open_ticks`, `close_ticks` | the decomposed package's clip that bakes that aperture's endpoints: its key count at its frame rate ÷ `SCItemDoorParams.DoorAnimationSpeed` (instance override, else class), in ticks rounded up (F8-1); 0 without a clip |
| lifts | per entity whose class has `SCItemElevatorParams`: entity id; `MaxSpeed`, `EasingDistance`, `OpenWaitTime` (ticks, rounded up); the carriage's objects (whose source placement is the carriage or one of its riders, by `parent_entity_id`); the carriage's gate apertures (riders that are door rigs); the stops in chain order (positions, pack basis) with each stop's landing-door apertures (the path node's EntityLinks); the gateway apertures (targets of the lift's and its panels' interaction links with a door verb) with, for each, the stops whose legs pass it and the stops at which the carriage's `Arrived at <n>` link closes it; the rest stop | WP-P5 §4's `interiors[].lifts[]` and `interaction_links[]`. C2 `CRUS_Hercules_Lift_Platform` (`ea08b529-…`): 3.5 m/s, 5.1 m, 4 s; three stops at container z −14.65, −7.875 (rest), −0.5; gate, two landing doors, the belly hatch as gateway for legs to and from the ground stop, closed on arrival at 1 and 2 |
| door sensors | per proximity sensor bound to an aperture: its box (centre and half extents, µm, pack basis), the apertures it opens, its exit delay (ticks, rounded up) | the sensor entity's volume and `exitDelay` as DOORS-1 exports them (C2 `Door_Ship_Sensor_Proximity_1x1x1`: 1 m box, 0.5 s) (Read) |
| ladders | per ladder placement: entity id; transform (origin at the bottom, axis up, facing); `height`, `playerHorizontalOffset`, `mountClimbDistanceFromBottom`, `stopClimbDistanceFromBottom`, `stopClimbDistanceFromTop{Back,Left,Right}`, `movementSpeedUpwards`, `movementSpeedDownwards`, `movementSprintUpSpeedScale`, `movementSprintDownSpeedScale`, `movementAcceleration`, `movementInertiaDecayRate` (rungs per second, per second², ratios), the auto-mount radii (walk, run), `approachAngle` and `facingAngle` at each end, the top exits, `userIgnoreStaticCollisions`, `animationTravelDistance`; per clip (`mount_bottom`, `mount_top`, `climb`, `dismount_bottom`, `dismount_top`): root displacement (µm, ladder frame) and duration (ticks) | the placement's `ladder.definition` and `ladder.motion` as `SCLadderRecords.cpp` reads them (Read); the clips as the ladder runtime selects them |
| seats | per `Seat` pose: its id (the seat's port), the enter clip's duration, the exit sequence's duration (the Deselect and Deploy clips and the exit clip, in ticks), the exit end (the seat attachment composed with the exit clip's root displacement: µm and quaternion, pack basis) | the seat access records and clips as `SCSeatRuntime` selects them (WP-P6) (Read) |

### 3.3 Conversion

F8-1: a DataCore `f32` is converted from its exact value, half away from zero, once, at write time: metres → µm,
m/s → µm/s, rates and scales → ppm, degrees → µdeg. Clip durations: `⌈keys ÷ fps ÷ speed × 60⌉` ticks, exact
rational. Each stored integer keeps its record path (as F3's `Interpreted` values do).

### 3.4 Requirements and admission (every operand of §4–§6 is bounded here)

- **Requirements.** A ship requires `(interior, 1)` besides its model's and F6's pairs; a walker requires `(actor, 1)`.
  Checked at session creation and at `Create`. Older bundles are refused (`UC_INCOMPATIBLE`) and re-prepared.
- **Admission** (session creation; the refusal names the section and field):
  - speeds `≤ 10⁸` µm/s (100 m/s); direction scales and sprint scales in `[0, 10⁶]` ppm (≤ 1.0; the data's are 0.5–1.25,
    so the ladder sprint scales are admitted in `[0, 2 · 10⁶]`); `inertia`, `inertiaAccel` in `[0, 6 · 10⁷]` ppm
    (≤ 60/s); angles in `[0, 90°]`;
  - stance radius and half-segment in `(0, 500,000]` µm, `hc > r + h`, leg gap `≤ 2,000,000` µm, `capsuleAxis` exactly
    (0, 0, 10⁶) ppm for Stand, Crouch and Ladder; `jumpHeight ≤ 2,000,000` µm; spread sizes in `(0, 2,000,000]` µm;
  - grid gravity ≤ 2³⁰ µm/s² per component (F5's bound);
  - per vehicle: ≤ 1,024 apertures (the C2 has 46), `open_ticks`, `close_ticks` ≤ 2¹⁶ (the writer refuses a
    `DoorAnimationSpeed` or clip frame rate ≤ 0); ≤ 64 lifts, each 2 to 64 stops strictly monotone along exactly one
    pack axis (no bends, Declared), `MaxSpeed` in `[1, 10⁸]` µm/s, `EasingDistance` in `[1, 10⁹]` µm, `OpenWaitTime`
    ≤ 2¹⁶ ticks, every leg's plan `N ≤ 2²⁰` ticks (§6.3, checked for every stop pair), carriage objects valid and
    disjoint between lifts; ≤ 256 sensors, half extents in `[1, 10⁸]` µm, exit delay ≤ 2¹⁶ ticks;
  - ladders (≤ 64 per vehicle): height in `[1, 10⁸]` µm; `animationTravelDistance` (rungs) in `[10⁵, 10⁸]` ppm
    (0.1 to 100 rungs); the climb clip's root rise in `[10³, 10⁷]` µm; so the metres per rung
    `ρ = rise ÷ travel` lies in `[10, 10⁸]` µm, and the admission also requires `ρ ≤ 2 · 10⁶` µm (2 m per rung);
    speeds in `(0, 10⁸]` ppm of rungs/s, `movementAcceleration` and `movementInertiaDecayRate` in `(0, 10⁸]` ppm of
    rungs/s², sprint scales in `[0, 2 · 10⁶]` ppm; the resulting climb targets ≤ 10⁸ µm/s (F8-14);
    `playerHorizontalOffset`, the auto-mount radii and every clip root displacement ≤ 5 · 10⁶ µm; clip durations 1 to
    2¹⁶;
  - seats: clip durations 1 to 2¹⁶; exit ends within 5 · 10⁶ µm of the seat per axis;
  - **transition reach** `T_MAX` = 16 m per axis (§6.6): every admitted endpoint pair of a ladder or seat lies within
    it by the bounds above (≤ 5 m offsets plus a ≤ 5 m reach);
  - per contact section: ≤ 2²⁰ triangles (the broad phase's bound, §4.5).

### 3.5 Writer, prep and archive test

- `scviewer sim-pack <vehicle>` writes `vehicle`, `flight`, `quantum` (F6) and `interior`; `scviewer actor-pack
  <class> <out>` (new) writes `actor`. Prep adds the actor pack to every scenario and to the bundle's inputs after the
  vehicle packs; `scenario-verify` checks each vehicle pack's sections and exactly one `actor` section per bundle.
- `crates/scviewer-core/src/actor_data.rs`, `interior_data.rs` extract; `crates/uc-pack/src/actor.rs`, `interior.rs`
  hold the codecs with `Section::validate` (the same checks at encode and in-memory admission).
- **Archive test** (`cargo test -p scviewer-core --test actor_interior -- --ignored`, at prep): every §3.1 value for
  `Player` (the five selected GUIDs included), the C2's grid, lift (stops, gate and landing doors), ladder (7.25 m,
  right-only top exit) and seats, the Golem's and Gladius's interiors, each against `scviewer record` read
  independently; every aperture duration against its package clip.

## 4. The motion law (PR 2)

`crates/uc-rules/src/walk/`: `mod.rs` (the step), `input.rs`, `ground.rs`, `sweep.rs`, `traverse.rs` (PR 3). F8-n are
§10.1's rounding rows.

### 4.1 Where the walker steps in the tick

WP-F4 §1's order (as WP-F6 §7.3 extends it), with walkers last:
1. **Commands** (stage 1): `UC_WALK` latches input and executes its action; system commands apply (§6).
2. **Environment** (stage 2): F5's sample for every entity from the stage-1 snapshot, walkers included (§5.1).
3. **Ships and bodies** (stages 3–5, F6's stage 3q included), in persistent-id order, as today.
4. **Lifts** run their phase machine (§6.3); aperture demands from the previous tick's sensors apply (§6.2).
5. **Walkers** (stages 3–5), in persistent-id order: each reads ships' end-of-tick poses, carriage offsets and
   aperture collisions for tick `k`, and only its own walker state. Walkers do not collide with each other (§16), so
   their order does not change outcomes.
6. **Crossings** (stage 6): F5's body crossings for every entity (walkers through §5.2's walker relocation), then the
   walker membership crossings of §5.2, then the sensors' occupancy (§6.2), whose demands apply from the next tick.

### 4.2 Input to desired velocity

A latched input is **live** at tick `k` when `k < expires` and its `pose_epoch` equals the walker's. Its move, gait,
crouch and jump sequence are relative to the walker's body, so they stay live across a membership change (the
relocation carries the facing). Its **facing** is absolute in the frame it named, so it applies only while the latched
`(frame, membership)` also equal the walker's. Without a live input the move is zero, no jump is taken and the stance
stays.

- **Gaits** 0 WalkSlow, 1 WalkMid, 2 WalkFast, 3 RunSlow, 4 RunFast, 5 Sprint; default from the actor (`FastRun` = 4).
  A zero speed falls back to the nearest lower nonzero gait, else `defaultSpeed` (Declared).
- **Direction** `m = (f, r)` ppm, each in `[−10⁶, 10⁶]`; if `f² + r² > 10¹²`, `m ← ⌊m · 10⁶ ÷ ⌈√(f² + r²)⌉⌋` (F8-4),
  so `|m| ≤ 10⁶`.
- **Direction scale** (Declared selection of Sourced scales): `f > 0, r = 0`: 10⁶; `f > 0, r ≠ 0`:
  `strafeForwardSpeedScale`; `f = 0, r ≠ 0`: `strafeSpeedScale`; `f < 0`: `backwardSpeedScale`.
- **Facing vectors** `F = (cos ψ, sin ψ, 0)`, `R = (−sin ψ, cos ψ, 0)` in ppm (F8-3). In the pack basis +X is forward,
  +Y right: a positive yaw turns right.
- **Desired velocity** (frame axes, v-units) `v_des = ⌊s · c ÷ 10⁶⌋ · (f F + r R) ÷ 10¹²` per axis, truncated (F8-4),
  `s` the gait speed in v-units (≤ 6 · 10⁹), `c ≤ 10⁶`: `|v_des| ≤ s ≤ 6 · 10⁹ < 2³³`. `groundSlopeSpeedScale` is 0 in
  the data and is applied as "no slope scaling" (a nonzero value is refused at admission until a later package reads
  it).

### 4.3 One Walking tick, in order

Let `g` be the walker's gravity (µm/s², frame axes, §5.1), `g₀` the grounded flag at the tick's start, `v_sup` the
stored `support_vel`. All velocities saturate at ±2⁴⁰ v-units per axis (about 18.3 km/s; §10.2).

1. **Grounded** (`g₀ = 1`): `u = vel − v_sup`.
   - Horizontal: `u_xy ← u_xy + ⌊(v_des − u_xy) · k ÷ (6 · 10⁷)⌉` per axis (F8-5), `k = inertiaAccel` when
     `|v_des|² ≥ |u_xy|²` (squares in `i128`), else `inertia`. At 50/s a tick closes 5/6 of the gap; a gap of one
     v-unit rounds to one for any `k ≥ 30/s`, so the target is reached exactly; a smaller admitted rate stops short by
     at most `6 · 10⁷ ÷ (2k)` v-units. **The law is Declared** (CryEngine's reading of the two fields); the rates
     are Sourced.
   - Vertical: `u_z ← 0`.
   - **Jump.** If the input is live and its jump sequence differs from `jump_seq`, the sequence is **consumed**
     (`jump_seq` ← it) in every case; the jump happens when also `useJump` is set, the stance is Stand or Crouch and
     `g_z < 0`: `u_z ← v_j = 60 · ⌊√(2 · |g_z| · jumpHeight)⌋` (F8-6) and `jumped ← 1`.
   - `vel ← u + v_sup` (always, so a jump inherits the support's velocity). Gravity does not act this tick.
2. **Airborne** (`g₀ = 0`): `vel ← vel + g` (exact: µm/s² are v-units per tick). A jump sequence that differs is
   consumed and ignored. No input acts (`airControl` 0), no drag (`airResistance` 0).
3. **Move**: `d = vel` s-units, through collide and slide (§4.5).
4. **Ground** (§4.6), when `g_z < 0` and either `g₀ = 1` and `jumped = 0`, or `g₀ = 0` and `vel_z ≤ 0`.
   Otherwise `grounded ← 0`, support cleared.

**Witness.** On a flat floor at rest under −9.81 m/s²: `v_j` = 187,925,460 v-units (3,132,091 µm/s). The takeoff tick
moves `v_j`; each later tick adds `−9,810,000` then moves; the feet rise for 20 ticks by
`Σ_{i=0}^{19}(v_j − 9,810,000 i)` = 1,894,609,200 s-units (**526.280 mm**, 26.3 mm above the continuous 0.5 m), then
descend and land on the floor. From a carriage rising at `w` v-units per tick, the takeoff moves `w + v_j`.

### 4.4 The capsule and its contact set

The capsule of the walker's stance: axis the frame's +Z, radius `r`, half-segment `h`, centre `feet + hc`. The
**contact set** of a walker in frame `W` at tick `k` (members, each a contact section, its layers and its link to `W`):
1. `W`'s own geometry: a ship frame's vehicle section (with that ship's aperture collisions and carriage offsets,
   §6.2–6.3), `Deck`, and `Hull` only when the capsule's axis segment is outside the ship's `Grid` volume at the
   tick's start (`contact::walk`'s rule); a content frame's environment section, `Deck` and `Hull`, apertures at their
   initial state.
2. If `W` is a ship frame, its parent frame's geometry (as in 1), through the ship's link.
3. Every ship whose frame's parent is `W`, and, when `W` is a ship frame, every other ship whose frame's parent is
   `W`'s parent: its vehicle section with its aperture collisions and carriage offsets, `Deck`, and `Hull` unless the
   axis is inside that ship's grid; through the links.
4. A ship farther (an exact integer bound on its pivot distance) than its `HullBox::reach` plus `hc + h + r` plus
   `|d|` is skipped (outcome-neutral).

Members are ordered 1, 2, then ships by persistent id. Another frame's geometry is queried in its own coordinates: the
sweep's start and displacement are carried down or up the links (F8-7), the capsule axis carried as a direction, the
hit normal rotated back. **A carry a link refuses refuses the walker's whole move for the tick** (position and velocity
unchanged, counted in `UcStatus`; Declared): the walker never moves through geometry it could not test.

### 4.5 Sweeps

**Broad phase** (`uc-rules/src/broad.rs`, shared with F7; whichever lands first owns it). A static bounding-volume
hierarchy per contact section, built once at session creation, outcome-neutral:
- nodes hold integer AABBs; a node with more than 8 triangles splits at the median of its triangles ordered by the
  integer centroid (the vertex sum) along the node's longest axis (ties to the lower axis), then by `(object,
  triangle)`; memory is at most `2n` nodes of 32 bytes plus `n` indices (`n ≤ 2²⁰`, §3.4); depth ≤ 64;
- a query returns every triangle whose AABB meets the query AABB, in `(object, triangle)` order;
- `Grid` triangles have their own tree.
A test compares every query with a brute-force scan on random and adversarial (one huge triangle, degenerate,
coincident) sections and the C2 pack. Build time and memory for the C2 and the route bundle are reported.

**Narrow phase** (`contact::capsule_cast`, new). A capsule (segment `c ± u h`, unit axis `u`, radius `r`) translating
by `d` meets a non-degenerate triangle at the earliest `t ∈ [0, 1]` with `dist(segment(t), triangle) ≤ r`: the ray
`c + t d` against the Minkowski sum of the triangle, the segment and the ball, solved over its features in this fixed
order:
1. the triangle's face at `+u h` and at `−u h`, each offset by `r` along the face normal facing the ray; valid when the
   hit lies in the closed triangle (barycentric coordinates ≥ 0, computed in binary64); skipped when `u` is parallel
   to the face (they coincide with feature 2);
2. the three parallelograms `edge ⊕ [−u h, u h]`, offset by `r` along their outward normals; valid inside the closed
   parallelogram; skipped when the edge is parallel to `u` (zero normal);
3. the six edge copies (`edge ± u h`) and three vertex segments (`vertex ⊕ [−u h, u h]`) as finite cylinders of radius
   `r`: the smaller root of the quadratic, valid when its parameter lies in `[0, 1]`;
4. the six vertex copies (`vertex ± u h`) as spheres of radius `r`: the smaller root.
Roots use `libm::sqrt`; a negative discriminant or a root outside `[0, 1]` is no hit. The earliest valid `t` wins;
equal `t` within a triangle keep the earlier feature; across triangles and members, the earlier `(member, object,
triangle)`. The normal is the feature's: the face or parallelogram normal, or the unit radial direction from the
cylinder axis or sphere centre to the hit, in ppm (F8-8). Degenerate triangles (zero integer normal) are dropped at
load (as `hull.rs`).

**Initial overlap** (Declared). The triangles within `r + 10⁻⁹` mm of the capsule at the sweep's start (the exact
segment–triangle distance in binary64) form the walker's **overlap set** for this sweep. They are left out of it: the
walker is not blocked by geometry it already intersects, in any direction, and every other triangle blocks as usual.
The set depends only on the start pose, never on the requested motion, so a walker inside a closed door's slab, under
a carriage that moved onto it, or placed into geometry can always leave; it can also pass through what it intersects
(the consequence, §14). The ground probe's `t = 0` rule (§4.6) is the same rule for the probe sphere. A walker whose
start capsule intersects anything is counted in `UcStatus` (`walk_overlaps`).

**Coordinates.** Each query rebases on the start's floor millimetre in the member's frame: points `p − o` exact in
`i64` then `f64` (`|p − o| < 2³³`), the start remainder `rem ÷ 3,600,000` and `d ÷ 3,600,000` (one IEEE division
each). Only `t` and the normal leave a query.

**Collide and slide** (at most 4 iterations, Declared):
1. If `d_i = 0`, stop. Otherwise sweep by `d_i` against the contact set less the overlap set; the earliest hit over all
   members.
2. No hit: move by `d_i`; stop.
3. A hit at `t`: move by `⌊t' · d_i⌋` per axis toward zero (F8-9), `t' = max(0, t − 1 mm ÷ |d_i|)` (the **skin**,
   1 mm, Declared, F4's `C`).
4. `x ← x − n (x · n) ÷ 10¹²` (F8-10) for the remainder `x = d_i − moved` and for `vel`; iterate.
After four iterations the remainder is dropped.

**The oracle.** An independent implementation in exact rational arithmetic (the 256-bit integers F5's oracles use, or
`num-bigint` rationals in the test crate) finds the earliest contact by bisection on the exact squared
segment–triangle distance to 2⁻⁴⁰ in `t`. `capsule_cast` must miss where the oracle misses (outside the 10⁻⁹ mm grazing
band) and agree on `t` within `2⁻³⁰ + 10⁻⁶ mm ÷ |d|`, normals within 10⁻⁶. Cases: 10⁵ random (arbitrary unit axes,
not only +Z), and adversarial: grazing at distance `r` exactly and `r ± 10⁻⁶` mm; motion parallel to a face, an edge
and an axis; `u` parallel to the face and to each edge; zero-area triangles; initial overlap at every feature; points
at ±2³¹ mm from the rebase origin; every N6 capsule query of the contact gate (whose public millimetre rounding is not
the oracle).

### 4.6 Ground, steps and slopes

**Walkable triangles.** A triangle is walkable for an actor when its face normal, oriented to the walker frame's +Z,
makes at most the actor's `maxClimbAngle` (the stored value, never a constant) with +Z: `n_z ≥ cos(maxClimbAngle) ·
|n|` in binary64 (F8-2). A table per (actor, contact section) is built at session creation for the section's own
frame; a member seen through a rotated link is tested at query time with the carried +Z. `minFallAngle` and
`minSlideAngle` are carried and unused (Declared).

**The ground step** (step 4 of §4.3), in order:
1. **Probe.** A sphere of radius `r_g = min(spread) ÷ 2` (125,000 µm for Stand, Declared reading) sweeps down the
   frame's −Z, its lowest point from `feet + g` to `feet − s`; `s` = `g` when `g₀ = 1` (stairs down), else
   `max(0, −vel_z)` (this tick's fall). Hits at `t = 0` are ignored (geometry above the leg gap is the capsule's).
   The **support candidate** is the first hit on a walkable triangle; a first hit on a non-walkable triangle gives no
   candidate.
2. **Vertical adjustment.** With a candidate, the target feet height is the sphere's lowest point at the hit (F8-11).
   The capsule sweeps from its position to the target along ±Z (§4.5's cast):
   - unobstructed: the feet reach the target; `grounded ← 1`, the support recorded, `vel_z ←` the support's;
   - obstructed going **up** (a ceiling or overhang over the step): the feet stay; `grounded ← 1` on the current
     support if the walker was grounded, else 0;
   - obstructed going **down** by a walkable face: that face is the support; by a non-walkable one: the feet stop
     there, `grounded ← 0`.
3. **No candidate**: `grounded ← 0`, support cleared; the walker falls from the next tick with its velocity.

So the walker steps up onto a walkable top within the leg gap (Stand 590 mm, Crouch 350 mm) when its capsule fits
above it, and steps down within it. A narrow ledge supports the walker when the probe sphere finds it (a 0.25 m foot,
Declared). On a walkable slope the horizontal move and the probe keep the feet on it (no slope speed scaling: the
data's `groundSlopeSpeedScale` is 0); on a non-walkable one there is no support and collide-and-slide makes an airborne
walker slide down.

**Support velocity**, always in the walker's frame. The support's **local velocity** is the carriage's velocity this
tick for a carriage triangle (§6.3, in its ship's frame) and zero otherwise. `support_vel` is the point velocity of the
probe's hit point in the walker's frame: the local velocity carried through the member's links with the hit point as
`r` (`v_s + R v + Ω × R r` per link, F4's link algebra, F8-7). For member 1 of a content frame it is zero; for member 1
of a ship frame it is the local velocity; for a ship seen from its parent (members 2 and 3) it includes the ship's
translation and `Ω × r`. So a rider that relocates to the hangar at the ground stop keeps a support velocity that is
the carriage's plus the ship's point velocity, and a walker on a moving ship's exterior is carried. A carry the link
refuses, or a result beyond ±2⁴⁰ per axis, refuses the move (§4.4).

### 4.7 Stances

The live input's crouch flag selects Crouch while held. **Either change** happens only when the new stance's capsule at
the current feet touches no triangle of the contact set (a zero-length cast, every distance > `r`); otherwise the stance
stays and is retried next tick. Ladder and Seated stances belong to their modes. `StandSquashed` is not modelled.

### 4.8 Zero and tilted gravity

- `g_z ≥ 0` (zero gravity, or none pulling toward −Z): no probe, no jump; `grounded ← 0`; the walker keeps its
  velocity plus `g`; collide and slide act.
- `g` not along −Z with `g_z < 0`: the capsule stays upright in the frame; the probe runs along −Z; a grounded walker
  ignores `g`'s horizontal part, an airborne one is accelerated by all of `g`.
Every walker frame on the route has gravity along −Z (the hangar grids, the C2's grid). Both cases are Declared and
tested (§11).

### 4.9 Mode changes from the motor

The motor runs only in Walking mode. Ladder, Transition, Seated, SeatPending and SeatHold are §6's.

### 4.10 `Place`

`UC_WALK`'s action `Place` (§7.2): the target frame must be the walker's frame, its parent, or a ship frame whose
parent is one of those, the position admitted, the facing given. It is a **walker relocation** (§5.2) to the target
pose, not a carry: membership `+1` (checked; exhausted → `DENIED`), `vel ← 0`, `grounded ← 0`, Walking, Stand,
`discontinuity += 1`, support and transition cleared. Any later command naming the old `(frame, membership)` is
`STALE`. It serves the game's spawn and automation teleports.

## 5. Frames: gravity and membership

### 5.1 Gravity in ship frames (amends WP-F5 §3.1)

F5's walk gains one row for a **ship frame**: if the ship's `interior` grid has a nonzero, non-inheriting gravity, the
source is that grid with that vector, in the ship's frame, over the whole frame (a walker is in the frame only while
inside or within its exit band, §5.2). Otherwise the walk continues to the parent. The client's grid rule (Sourced)
applies unchanged. A walker aboard the C2 has −9.81 m/s² along the C2's −Z in a hangar and in deep space. A ship parked
in another ship's frame takes the carrier's gravity (no route case). Ships' own flight samples are taken in their
parent frames and do not change.

### 5.2 The walker relocation and membership crossings

**Walker relocation** (`walk::relocate`, used by crossings, F5's body crossings for walkers, seats and `Place`'s
checks): one commit, or nothing.
- **Position**: the feet carried link by link (F4 row 9).
- **Velocity**: the feet's point velocity carried (`v' = v_s + R v + Ω × R r`, F4's link algebra); `support_vel`
  carried by the same algebra, so the velocity relative to the support is preserved.
- **Facing**: the carried forward vector's frame-XY direction, `atan2` to µdeg (F8-12); a near-vertical forward vector
  (`|xy| < 10⁻⁶` of its length) keeps the old facing. `orientation` re-derived. **`angular ← 0`**: the frame's `Ω` is
  not carried into a walker's spin (walkers have none, Declared).
- **Support**: kept (its owner and triangle are frame-independent); `grounded` kept.
- **Membership**: `+1`, checked; with the carried velocity or support velocity beyond ±2⁴⁰, a position outside the
  admitted range, a refused link, the depth limit or an exhausted epoch, the relocation is refused and nothing
  changes (a crossing is retried next tick).

**Crossings** (stage 6, Walking mode only, at most one per tick). The **axis segment** runs from `feet + hc − h` to
`feet + hc + h`.
- **Exit.** A walker in a ship frame whose axis segment is outside the ship's `Grid` volume and farther than `r` from
  every `Grid` triangle relocates to the ship frame's parent.
- **Entry.** Otherwise, for each ship whose frame's parent is the walker's frame, in persistent-id order: the axis
  segment carried down the ship's link inside or touching its `Grid` volume (`in_grid`, with the carried axis)
  relocates the walker into that ship's frame; the first such ship wins.
- **Hysteresis** (Declared): entry at the first touch, exit only when the whole capsule has left; the band is `r`
  (360 mm standing), against a relocation error of micrometres (WP-F3 §6), so a walker on the boundary cannot
  alternate.
A walker in a content frame leaves it by position only through F5's body crossings.

### 5.3 Ship → hangar, and the walk out at Lorville

- **c2_hangar** (the traversal automation scenario: the C2 has the lift, the ladder, the doors and the seats the
  automation exercises): the C2's frame is a child of the hangar's content frame
  (`environment_frames`). Walking down the rear ramp the walker leaves the C2's grid and relocates to the hangar frame;
  walking back up it enters the C2's frame.
- **The route** (`phase1_route`): the route ship is the **Golem** (WP-F0: the C2 does not fly the trip; it serves
  the clearance tests and, here, the traversal automation). The walk-out is: the walker leaves the Golem's pilot seat
  (its exit sequence and exit end, §6.4), walks out through the Golem's own geometry (its apertures, ladders or lifts
  as its `interior` section gives them), leaves the Golem's grid and relocates to the Lorville hangar frame, and stands
  on the hangar floor. PR 1's archive test prints the Golem's interior (grid, seats, ladders, lifts, apertures,
  sensors); PR 2 proves the path from the pilot seat's exit end to the hangar floor reachable on the Golem pack
  standing on the Lorville pad of the route bundle. If the Golem's exit needs a traversal F8 does not model (for
  example a ladder outside its grid), PR 1 reports it as a blocker to the coordinator before PR 2 starts.
- **Hangar → body is not on the route.** The hangar's grid is `WholeFrame` and the route has no city geometry (WP-F0
  decision 6). F8 reads WP-F0's "walk out" as out of the ship into the Lorville hangar (§13 Q1, pending; it affects
  only PR 4's route run).

### 5.4 Stale epochs

- **Commands.** `UC_WALK` is fenced by `(frame, membership)` in its header and `pose_epoch` in its payload: after any
  relocation (crossing, seat, `Place`) or seat transition, a command naming the old epoch is a terminal `STALE`. The
  input latched before a crossing keeps its body-relative move for its hold; its absolute facing stops applying at the
  crossing (§4.2). A pose-epoch change ends the latch.
- **Samples.** Each carries the frame, membership and pose epochs and a sequence number; the ring and observers apply
  samples in sequence order only (§7.5).
- **System commands** apply only when their registrar epoch advances (§6.1).

"Zero stale-epoch applications" (§11) is measured as: no `APPLIED` `UC_WALK` receipt whose fence or pose epoch is
older than the walker's at its tick, and no sample applied by an observer after one of a newer epoch.

## 6. Traversal: doors, lifts, seats and ladders

### 6.1 Intents, the registrar's latest state, and what is guaranteed (PR 3)

**What Unreal sends: intents only.** A player's or script's decision at the moment it is made, never a timing or
geometry judgement of the presentation:
- `UC_WALK`: move, facing, gait, jump, crouch; `MountLadder` on the use key; `Place` (spawn at the scenario's start
  pose from data, or an automation teleport, an explicit test input);
- `UC_LIFT_CALL`: a stop requested by a lift button or a floor panel (§6.3);
- registrar requests: a door order (the use key or Ship Link), a seat claim or release (the use key), a lift grant.
Every timing and geometry decision that changes canonical state is the rules': door sensors (§6.2), the lift's queue,
doors and departure (§6.3), seat entry and exit timing and clearance (§6.4), ladder auto-mount, reach and dismount
(§6.5). The game's checks (`StandingClear`, `LiftPathObstacles`, its door sensors, its lift state machine) remain
only as user-interface pre-checks and presentation, with no canonical effect. Fall recovery is removed from the game
under the driver: a fallen walker stays where the rules put it.

**The registrar's latest state.** For the resources F8 reads, the rules take the registrar's **latest** state as a
system command, as `UC_PILOT` does:

| Resource (key, §8) | Latest state read | System command (bound sessions) |
|---|---|---|
| Ship door (aperture) | value (`open`, `locked` bits), epoch, tick of the last change | `UC_APERTURE` |
| Ship lift | holder, epoch | `UC_LIFT_HOLDER` |
| Ship flight control | holder, epoch | `UC_PILOT` (WP-F4 §3, now read from the incarnation key) |
| Seat pose (the actor's) | seat (ship incarnation, pose) or walking, pose epoch | `UC_SEATING` |

- The host of a bound session reads these in its `Registrar::advance(tick, read)` call every tick (the read list gains
  the incarnation-keyed resources of its live ships and its actor's pose) and submits a system command for the next
  tick when an epoch differs from the last one submitted (source sequence and request zero, no lane, no receipt). A
  busy registrar (`try_lock`) skips that tick's read (counted, `UcStatus.registrar_skips`).
- A system command applies only when its epoch is greater than the stored one. Restore keeps the stored epochs; the
  host re-reads and submits whatever is newer.

**The guarantee, stated as it is** (Declared; finding r2-1). The rules apply the registrar's latest state **when the
session reads it**, not when the registrar decided it, and do not reconstruct missed intermediate states:
1. **Replay.** Canonical outcomes are a function of the session's command log, system commands included at the ticks
   they applied; replay reproduces them exactly. Walkers live only in their own session (§2.1), so no other session
   needs the same outcome.
2. **Lag.** A registrar transition decided at registrar tick `t` is applied at the session's first successful read
   after it: the lag is one tick plus the skipped reads. The game measures it (`registrar_skips`, lag p50/p99/max in
   `/sim/walker`); the acceptance (§11 PR 4) requires p99 ≤ 1 tick and max ≤ 6 ticks over the automation and the hour
   run.
3. **What a lag changes**, and nothing else: a door's collision changes later (an opening blocks longer; a closing
   blocks later, so a walker may pass a door the registrar closed up to the lag earlier); a seat transition starts
   later; a lift holder change fences calls later. A claim and release both decided between two reads leave the walker
   walking where it was: the pose epoch advances by two and no transition runs, which the registrar's own final state
   (walking) agrees with.
4. **Not guaranteed**: that a session with skipped reads ends where an uninterrupted session would. The tests (§11
   PR 3) check instead that a session with skipped or delayed reads equals an **unbound** session fed the same system
   commands at the ticks the bound one applied them, and that each outcome of item 3 occurs as stated (positions and
   modes, not only the final grant).

**Incarnation-keyed resources** (PR 3; the F1 brief §6's "Registrar fencing", which F9 owns on the game side). Every
resource that belongs to a ship is keyed **exactly** by `(kind, ship id, ship generation, ordinal)`, with no hash:
- `Resource::ShipSeat`, `ShipDoor`, `ShipLift`, `ShipFlight { ship: u64, generation: u32, ordinal: u32 }` (kinds
  `UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10, `UC_SHIP_LIFT` 11, `UC_SHIP_FLIGHT` 12; `ShipFlight`'s ordinal is 0). The
  ordinal is the vehicle section's `Seat` pose, the aperture or the interior section's lift.
- **Flight control follows the pilot seat's incarnation.** A pilot-seat claim on `ShipSeat(s, g, p)` acquires
  `ShipFlight(s, g, 0)` in the same decision (today's `grants.rs` rule, keyed); its release, renewal and expiry act on
  both keys of that incarnation. The host reads `ShipFlight(s, g, 0)` for `UC_PILOT` of the ship incarnation `(s, g)`;
  WP-F4's per-ship `pilot_floor` (needed only because the old key outlived the ship) is retired. `FlightControl(id)`
  and `Seat(id)` remain only for the toy and Phase 0 tests and are refused for ships in a pack session.
- `UcGrantCommand` v3.4 (64 bytes) appends `generation u32` (48), `ordinal u32` (52) and 8 reserved bytes; every grant
  call naming a resource takes it. Old kinds keep both zero; ship kinds require `generation ≥ 1`. The seat catalog uses
  the same key (`UcSeatSpec` v3.4, 40 bytes: `generation u32` (32), `ordinal u32` (36)), with the `pilot` flag.
- `Registrar::retire_incarnation(ship, generation)`, called by the host when its `Destroy` of the ship applies (and by
  F9's game teardown): every row keyed by that incarnation is reclaimed, vacant ones at once, held ones when released
  or expired (within one TTL). A re-created ship has a new generation, so no lease, value, epoch or catalog entry of
  the old incarnation is visible to it, and a delayed claim, write, renewal or release on an old key changes nothing a
  live incarnation reads.
- **Not incarnation-keyed, by design**: pads (environment content), Garage entries (fleet records that outlive
  incarnations), contact groups and actor poses (the actor outlives its walker incarnations; the pose epoch carries
  over, and a new walker takes the registrar's current epoch from its first `UC_SEATING`).
- `SCGrants::DoorId` and the lift and seat keys of a mapped aperture, lift or seat become these keys in PR 4 (§9.5);
  unmapped rigs keep today's keys and have no rules effect.

### 6.2 Apertures (PR 2)

- **State**, per ship incarnation and aperture: `target` (open or closed), `since`, `epoch` (from the registrar),
  `locked`; and, for an aperture with a sensor or bound to a lift, its rules-driven demand (below). Initially the
  pack's `initial_open` (absent: closed), `since` 0, `epoch` 0, unlocked, no demand.
- **The effective target** at tick `k` is open when the registrar's `target` is open, or when a rules demand is open and
  the aperture is not `locked`. Its **since** is the tick at which the effective target last changed (kept in state).
- **Collision at tick `k`**: open triangles exactly when the effective target is open and `k ≥ since + open_ticks`;
  closed otherwise (Declared: closed during any clip; closing blocks at once).
- **`UC_APERTURE`** (system): ship incarnation, aperture, `open`, `locked`, `epoch`. Applied when `epoch` is greater:
  `target` and `locked` replaced; the effective target is recomputed at the apply tick.
- **Sensors** (rules-driven, PR 2): at stage 6 of each tick, a sensor is occupied when any walker's capsule in that
  ship's frame, or seen through the ship's link, meets its box (exact integer AABB test of the capsule's bounding box
  against the box, Declared). Its apertures' sensor demand is open while occupied and for `exit_delay` ticks after the
  last occupied tick, closed afterwards. Unreal's own door sensors no longer order these doors under the driver.
- **Lift-bound apertures** (gates, landing doors, gateways) take their demand from the lift (§6.3); the registrar does
  not write them under the driver.
- Content-frame apertures (hangar doors) stay at their initial state (Declared). Ships' hull contact is unchanged.

### 6.3 Lifts (PR 2): the rules run the lift

The rules own the lift's queue, doors, departure and motion, from data and intents, following WP-P5's reading of the
game's logic (Read) with the simplifications marked Declared. `FSCLift` becomes presentation and button routing.

- **State**, per ship incarnation and lift: `phase` (Idle, Closing, Gateway, Moving, Opening, Dwell), `at`, the leg
  (`from`, `to`, `start`) when Moving, `until` (the tick the current phase ends), a queue of at most 5 distinct stops
  (Declared, N5b's `MaxQueuedStops`), the direction of the last leg, `holder`, `epoch`. Initially Idle at the rest stop,
  gate and landing doors closed.
- **`UC_LIFT_HOLDER`** (system): the registrar's latest `(holder, epoch)` of `ShipLift(s, g, l)`.
- **`UC_LIFT_CALL`** (actor; §7.3): ship incarnation, lift, stop, epoch, actor. Applied (queued) when the actor is the
  holder at that epoch (an unbound session takes the payload's actor), the stop exists and the queue has room;
  otherwise `DENIED` with a reason (1 not holder, 2 queue full, 3 unknown stop or lift). A stop already queued or equal
  to `at` while Dwell or Idle is accepted and changes nothing (it reopens nothing; Declared).
- **Each tick**, after ships and bodies and before walkers (§4.1 step 4), in lift order:
  1. **Idle** with a non-empty queue: choose the next stop, the queued stop nearest to `at` in the last direction, else
     the nearest (ties: the lower index) (Read: WP-P5 §5 step 1); if it is `at`, remove it and go to Opening; else
     Closing, with the gate and `at`'s landing doors' lift demand closed and `until = k + max(close_ticks)` (0 if none).
  2. **Closing** at `until`: if the leg passes gateway apertures (§3.2), set their demand open and go to Gateway with
     `until = k + max(open_ticks)`; else go to the departure check.
  3. **Gateway** at `until`: the departure check.
  4. **Departure check**: every gate and `at` landing door has closed collision, every gateway of the leg open
     collision, and no walker's capsule other than a rider grounded on the carriage meets the carriage's swept AABB
     over the leg (exact integer AABBs in the ship's frame, walkers carried into it). Clear: Moving, the leg
     `(at, next, k)`. Blocked: stay, re-checked each tick (`blocked` flag published).
  5. **Moving** at `start + N`: `at ← to`, remove `to` from the queue; close the gateways whose `Arrived at` link names
     `to`; Opening with the gate and `to`'s landing doors' demand open, `until = k + max(open_ticks)`.
  6. **Opening** at `until`: Dwell with `until = k + OpenWaitTime`.
  7. **Dwell** at `until`: Idle.
  `QueueWaitTime` batching and `IdlingPeriod` are not modelled (Declared); a holder change never interrupts a phase.
- **The leg plan** (Declared discrete form of WP-P5's Read trapezoid, `a = v² ÷ (2E)`). With `v` µm/s, `E` µm (both
  ≥ 1 by admission) and the leg length `L ≥ 1` s-units (exact from the stops):
  - `n_r = min(⌈120 E ÷ v⌉, ⌈√(2 E L) ÷ v⌉)` ramp ticks (the least `n` with `n v ≥ 120 E`, resp. `n² v² ≥ 2 E L`),
    `n_r ≥ 1`;
  - `n_c = max(0, ⌈L ÷ (60 v)⌉ − n_r)` plateau ticks; `D = n_r + n_c ≥ 1`; `N = 2 n_r + n_c` (`≤ 2²⁰`, admission);
  - the offset after `n` ticks: `s(n) = ⌊L n² ÷ (2 n_r D)⌋` for `n ≤ n_r`; `⌊L (2n − n_r) ÷ (2D)⌋` for
    `n_r ≤ n ≤ n_r + n_c`; `L − ⌈L (N − n)² ÷ (2 n_r D)⌉` for `n ≥ n_r + n_c`; `L` for `n ≥ N` (F8-13);
  - `s(0) = 0`, `s(N) = L`, non-decreasing; per-tick displacement ≤ `⌈L ÷ D⌉ ≤ 60 v ≤ 6 · 10⁹` v-units; its per-tick
    change ≤ `a + 2` v-units (exhaustive corner tests).
  - C2 hold → top (7.375 m): `n_r` 149, `n_c` 0, **N = 298** (4.97 s), peak 2.97 m/s. Ground → top (14.15 m): `n_r` 175,
    `n_c` 68, **N = 418** (6.97 s), peak 3.49 m/s (WP-P5: 4.96 s and 6.96 s).
- **Geometry.** The carriage's objects are authored at the rest stop; at tick `k` they are translated by
  `stop(from) − stop(rest)` plus `s(k − start)` along the axis while Moving, by `stop(at) − stop(rest)` otherwise
  (exact). Riders are carried by their support velocity (§4.6). The carriage never pushes a walker (the departure check
  keeps its path clear of standing walkers; one that walks in later is left in the overlap set, §4.5). Its own grid is
  not used: a rider stays in the ship's frame (Declared). At the ground stop the rider leaves the C2's grid and
  relocates to the hangar frame while standing on carriage geometry, with its support velocity converted (§4.6).
- A walker of another session cannot ride this session's carriage in Phase 1 (§2.1). N5b's follower presentation of
  other clients' lifts is unchanged and has no rules effect.

### 6.4 Seats (PR 3)

The registrar's seat grant installs the actor's pose (seat, epoch + 1); release and expiry install walking (epoch + 1).
The game requests the claim and the release on the player's use key, at once (intents); every timing after that is
the rules'.
- **`UC_SEATING`** (system): walker incarnation; the latest pose, seat `(ship, generation, pose)` or none;
  `pose_epoch`. Applied when the epoch advances: `pose_epoch` is taken in every case, and the target becomes that seat
  or walking.
- **Seat target.** Already Seated, SeatHold or entering that seat: nothing else changes. Otherwise **SeatPending** with
  the seat: the walker stops (`vel ← 0`, held, no motor, gravity ignored). Each stage 1 while pending, the seat is
  **resolved** when the incarnation is live, the pose exists, the walker is in that ship's frame or a walker relocation
  into it succeeds, and the feet are within **4 m per axis** of the seat pose (the seat's reach, Declared from the
  seats' 1.6 m access points, WP-P6). Resolved: a Transition (§6.6) from the feet to the seat pose over the enter clip,
  then Seated. Unresolved (the ship destroyed or re-created, content absent, a link refused, an exhausted epoch, out of
  reach): it stays pending, checked each tick, and nothing bypasses those checks. The game shows "Seat unavailable"
  and the player's next use key releases (an intent); the rules never release on their own.
- **Seated**: the feet at the seat pose's origin, its facing, no collision or motor; the ship carries the walker.
- **Walking target** (release or expiry) from Seated, a seat Transition or SeatHold: if the standing capsule at the
  exit end touches no triangle of the contact set, a Transition from the current pose to the exit end over the exit
  sequence's ticks (Deselect, Deploy and exit clips together, so the presentation plays them inside it), then Walking,
  Stand, airborne. If not clear: **SeatHold** at the current pose, re-checked each stage 1. From SeatPending the walker
  resumes Walking where it stopped.
- A new target during a transition starts from the current transition pose (within `T_MAX` by the reach above; if
  not, SeatPending).

### 6.5 Ladders (PR 3)

- **Mount conditions** for an end of a ladder in the walker's ship frame (all from data): Walking, grounded; the feet
  within the end's auto-mount radius (walk radius for gaits 0–2, run radius for 3–5) of the attach point (the end's
  point offset `playerHorizontalOffset` from the ladder plane); the direction from the attach point to the feet within
  `approachAngle` of the ladder's outward normal at that end; the facing within `facingAngle` of the direction to the
  ladder (cosines in binary64, F8-2).
- **Who mounts**: for an `autoMountable` ladder, the **rules** mount at the first stage 3 at which the conditions hold
  and the live input's move has a positive component toward the attach point (a deliberate approach), the ladder's
  remount delay (`remountDelayAt…`, ticks) having passed since the walker last left it. For any ladder, `UC_WALK`'s
  `MountLadder {ladder, end}` mounts when the conditions hold, else `DENIED`.
- **Mount**: a Transition over the mount clip to the climbing pose at `h₀` (`mountClimbDistanceFromBottom` at the
  bottom; `height` plus the top mount clip's root rise at the top, as `SCLadderRuntime.cpp:140-143` reads it), then
  Ladder.
- **Climbing** (Read: `SCLadderRuntime.cpp:313-335`, with the sprint scales, Declared use): `feet = base + offset +
  axis · h`; with `ρ = rise ÷ travel` (metres per rung, admitted in `[10, 2 · 10⁶]` µm), the live input's forward sign
  selects the target `movementSpeedUpwards · ρ`, `movementSpeedDownwards · ρ` or 0, times the sprint scales at gait 5;
  the rate moves toward it by at most `movementAcceleration · ρ` per second (nonzero target) or
  `movementInertiaDecayRate · ρ` (zero target) (F8-14); `h += rate`, clamped to `[stopClimbDistanceFromBottom,
  height − max(stopClimbDistanceFromTop over the allowed exits)]`. With `userIgnoreStaticCollisions` false the climb is
  swept (§4.5, Ladder stance) and stops at contact.
- **Dismount**: at the top clamp with an upward target, a Transition over the top dismount clip to the ladder top plus
  its root displacement for the first allowed exit (back, left, right; the C2 allows right only); at the bottom clamp
  with a downward target, the bottom dismount. Each end is clearance-checked like a seat exit; blocked, the walker stays
  at the clamp.
- Not modelled (Declared): jumping off, sliding, the mid-ladder exit.

### 6.6 Transitions (PR 3)

A Transition moves the feet in a straight line from `p0` to `p1` (both in the walker's frame) over `D ∈ [1, 2¹⁶]`
ticks: `p(n) = p0 + ⌊(p1 − p0) · n ÷ D⌋` per axis (F8-15), `vel = p(n) − p(n − 1)`; the facing turns along the shorter
arc in proportion; no collision, no crossing. At `n = D` the next mode starts.

**Reach** (finding r2-3). A transition starts only when `|p1 − p0| ≤ T_MAX` = 16 m (57,600,000,000 s-units) per axis;
otherwise it does not start (a seat stays SeatPending, a mount is `DENIED`, a dismount stays at the clamp). So every
transition tick moves the feet by at most `T_MAX < 2³⁶` s-units per axis and `vel ≤ T_MAX < 2⁴⁰` v-units: the
walker's velocity bound, the samples' proof (§7.5) and restore's checks hold for every admitted transition, the first
tick included. Interruptions and seat entries are covered by the same check. Tests: `|p1 − p0|` of exactly `T_MAX` and
`T_MAX + 1` s-units on each axis, with `D = 1`, on both targets.

**Descriptor** (canonical and published, §7.4): `kind u32` (1 seat enter, 2 seat exit, 3 ladder mount bottom, 4 mount
top, 5 dismount bottom, 6 dismount top), `ref u32` (seat pose or ladder ordinal), `seq u32` (incremented per
transition), `start u64`, `duration u32`, `p0` and `p1` (feet, s-units, `[i128; 3]` each), `facing0`, `facing1`
(`u32`), `next_mode u32`. Every publication carries it, so a late or resynchronized consumer reconstructs the
presentation from one baseline; the game plays the clips `kind` and `ref` name, warped onto `p0`, `p1`, `start` and
`duration`.

## 7. Commands, publication and samples (ABI v3.4)

`UC_CAP_WALK` = 65,536. Record versions stay 3; every new record and array follows F1's extension rule. F8 emits no
`UcEvent` (codes from 72 stay free).

### 7.1 `UC_CREATE` for a walker (PR 2)

Kind 3 (`UC_KIND_WALKER`), content = actor ordinal, frame, the feet (mm), velocity (mm/s; each axis within ±2⁴⁰
v-units after conversion, else `DENIED`), orientation (a yaw quaternion, else `DENIED`). In a bound session the
requested id must be `UcConfig.actor` (`UC_BAD_COMMAND`). The walker starts Walking, Stand, `pose_epoch` 1, airborne.

### 7.2 `UC_WALK` (22, PR 2)

Header: the walker incarnation and its fence (`frame`, `frame_epoch` = membership), as `UC_THRUST`. A bound session
requires the walker to be `UcConfig.actor`'s.

| Payload field | Type (offset) | Range |
|---|---|---|
| `pose_epoch` | `u64` (0) | ≥ 1 |
| `move_ppm[2]` | `i32` (8) | forward, right; each in `[−10⁶, 10⁶]` |
| `facing` | `u32` (16) | µdeg, `< 360,000,000` |
| `gait` | `u32` (20) | 0–5 |
| `jump_seq` | `u32` (24) | any |
| `crouch` | `u32` (28) | 0, 1 |
| `hold_ticks` | `u32` (32) | 1–60 |
| `action` | `u32` (36) | 0 none, 1 `MountLadder`, 2 `Place` |
| `action_ref` | `u32` (40) | MountLadder: ladder ordinal; Place: target frame |
| `action_end` | `u32` (44) | MountLadder: 0 bottom, 1 top |
| `place_mm[3]` | `i64` (48) | Place: the feet in the target frame, each within F4's admitted millimetre |
| — | (72–95) | zero |

- Out-of-range values or nonzero reserved bytes are `UC_BAD_COMMAND` at admission.
- Executed in log order: a fence or `pose_epoch` that does not match is `STALE`; a refused action (§4.10, §6.5) makes
  the command `DENIED` with nothing latched; otherwise the input is latched (`expires = tick + hold_ticks`), the action
  executed once, `APPLIED`.
- The game sends one per frame with a hold of 6 ticks; 60 ticks bound how long a lost client's input moves its walker.

### 7.3 Ship-state and seat commands

| Kind | Source | Subject (header) | Payload |
|---|---|---|---|
| `UC_SEATING` (23, PR 3) | system | walker incarnation | `ship u64` (0; zero: walking), `ship_generation u32` (8), `pose u32` (12), `pose_epoch u64` (16) |
| `UC_APERTURE` (24, PR 2) | system | ship incarnation | `aperture u32` (0), `open u32` (4), `locked u32` (8), reserved (12), `epoch u64` (16) |
| `UC_LIFT_HOLDER` (25, PR 2) | system | ship incarnation | `lift u32` (0), reserved (4), `holder u64` (8), `epoch u64` (16) |
| `UC_LIFT_CALL` (26, PR 2) | actor | ship incarnation | `lift u32` (0), `stop u32` (4), `epoch u64` (8), `actor u64` (16; must be `UcConfig.actor` in a bound session) |

Every other byte zero. System commands follow §6.1 (no receipt in a bound session; refused from callers there; accepted
with a receipt in an unbound session). `UC_LIFT_CALL` has a lane and a receipt; its `DENIED` result is
`(26 << 32) | reason` (§6.3's reasons), F6's tagged-result rule extended to kind 26 (checkpoint validator included).

### 7.4 Publication (PR 2; the transition descriptor from PR 3)

- Walkers appear in entity views and `UcMotion` like any entity (feet, velocity, orientation).
- **`UcWalker`** (176 bytes, entity id order): `size u32` (0), `version u32` (4), `entity u64` (8), `generation u64`
  (16), `mode u32` (24), `stance u32` (28), `facing u32` (32), `grounded u32` (36), `pose_epoch u64` (40),
  `discontinuity u32` (48), `jump_seq u32` (52), `ladder u32` (56), `seat_pose u32` (60), `seat_ship u64` (64),
  `seat_generation u32` (72), `ladder_h_mm i32` (76, floor), then the transition descriptor: `kind u32` (80), `ref u32`
  (84), `seq u32` (88), `duration u32` (92), `start u64` (96), `p0_mm[3] i64` (104), `p1_mm[3] i64` (128), `facing0
  u32` (152), `facing1 u32` (156), `next_mode u32` (160), reserved (164–175). The descriptor's positions are published
  as floor millimetres (presentation precision); the exact s-units stay in the checkpoint.
- **`UcLiftState`** (80 bytes, ship id then lift order): `size`, `version` (0, 4), `ship u64` (8), `generation u32`
  (16), `lift u32` (20), `phase u32` (24), `at u32` (28), `from u32` (32), `to u32` (36), `start u64` (40), `until u64`
  (48), `offset i64` (56, s-units from the rest stop along the axis, in the ship's frame), `vel i64` (64, v-units, the
  ship's frame), `queue u8[5]` (72, stop + 1 or 0), `blocked u8` (77), reserved (78–79). Every lift of every live ship.
- **`UcAperture`** (40 bytes): `size`, `version` (0, 4), `ship u64` (8), `generation u32` (16), `aperture u32` (20),
  `collision_open u32` (24), `effective_open u32` (28), `since u64` (32). Only apertures not in their initial state.
  Unreal presents sensor- and lift-driven doors from it.
- `UcStatus` v3.4 (96 bytes) appends `walk_carry_refusals`, `walk_overlaps` and `registrar_skips` (`u64` each).
- `UcBuffers` v3.4 (184 bytes: F6's 136 plus three pointer, capacity and stride triples) and `UcPublication` v3.4
  (152 bytes: `walker_count`, `lift_count`, `aperture_count`, reserved). The three arrays are covered together; mixed
  coverage is `UC_INVALID`. Layout asserts in Rust and C.

### 7.5 Walking samples (PR 3; re-sets the register's deferred row)

A **sample** is produced by the host of the walker's own session from canonical state (never by Unreal), and is not
canonical itself.

**`UcWalkSample`** (112 bytes): `size u32` (0), `version u32` (4), `actor u64` (8), `entity u64` (16), `generation
u32` (24), `frame u32` (28), `membership u64` (32), `pose_epoch u64` (40), `tick u64` (48), `pos_mm[3] i64` (56,
floor), `vel_mm_s[3] i32` (80, half away from the v-units, saturating at `i32`; the walker's ±2⁴⁰ v-units bound is
±18,325,000 mm/s, so it never saturates), `facing u32` (92), `mode u8` (96), `stance u8` (97), `grounded u8` (98),
reserved `u8` (99), `discontinuity u32` (100), `seq u64` (104). `seq` counts samples per walker incarnation from 1 and
never wraps.

**Rate** (Declared). The host emits a sample at tick `k` (at most one per tick) when any holds:
- `k − last ≥ 3` (at least 20 Hz);
- the frame, membership, pose epoch, mode, stance or discontinuity changed;
- the last sample's dead reckoning is off by more than 25 mm: `e = p_k − (p_last + v_last · (k − last))`, exact
  s-units, `|e|² > (9 · 10⁷)²` in `i128`. Evaluated only when no change above holds, so `k − last ≤ 2` and `|e| ≤ |p_k −
  p_last| + 2 · 2⁴⁰ < 2⁴⁴` (a tick moves the feet by at most `2⁴⁰` plus a 2 m snap plus a carriage step): `|e|² < 2⁸⁸`.
Bandwidth ≤ 60 × 112 B = 6.7 kB/s per walker, typically 2.2 kB/s.

**The ring.** The host posts each sample to the registrar (`Registrar::post_walk`, non-blocking). Per actor the
registrar keeps the **last 32 samples** ordered by the **cursor** `(generation, seq)`, compared lexicographically; a
sample whose cursor is not above the newest kept is dropped as stale (counted). A `UC_BUSY` post is retried next tick
before newer samples (the host keeps up to 32 unposted; beyond that the oldest is dropped, counted, and the gap is
visible in the cursor). `uc_registrar_walk_samples(actor, after_generation, after_seq, out, capacity)` (new) returns,
in cursor order, the kept samples whose cursor is above `(after_generation, after_seq)` (`(0, 0)` for all), and
`gap = 1` when a sample may be missing between the given cursor and the oldest returned: the oldest returned is
neither `(after_generation, after_seq + 1)` nor `(g, 1)` for a `g > after_generation` whose predecessor generation's
last sample is the given cursor (the registrar keeps, per actor, the last cursor of the previous generation for this
test). A walker re-created under the same actor starts at `(g', 1)` with `g' > g`; the observer treats the generation
change as a discontinuity. `UC_POSE` `Use` is retired (refused
`UC_INVALID` under `UC_CAP_WALK`); the registrar's `Pose` keeps `seat`, `frame` and `epoch`.

### 7.6 The observer (PR 3; verification; `ucsim/src/observer.rs`, non-canonical)

- **Input** only through `uc_registrar_walk_samples`, polled once per display tick, through a delivery channel that
  makes a sample visible `δ` ticks after it was posted (channel A: δ uniform in 60–140 ms, seeded, reordering allowed
  and resolved by `seq`; channel B: 20–400 ms with 5 % of polls skipped).
- **Cursor**: the observer keeps the last `(generation, seq)` it consumed and passes it on each poll.
- **Display time** = now − 200 ms. With two kept samples bracketing it and no change of generation, discontinuity or
  pose epoch between them, cubic Hermite on positions with their velocities. When their frames differ, the older one
  is converted into the newer one's frame with the frame link **at the older sample's tick** (position `p_s + R r`,
  velocity `v_s + R v + Ω × R r`) from the observer's link history: the last 64 ticks of the links between the frames
  its samples name, taken from the observing session's publication. A missing link, a gap, or a change of
  discontinuity or pose epoch: no interpolation; the newer sample is shown from its time.
- **No newer sample** at the display time: dead reckoning from the newest by its velocity for at most 6 ticks
  (100 ms), then hold.
- **Error** at a display tick: the Euclidean distance from the sender's canonical feet at that tick (from the sender's
  session, in its frame). Display ticks within 3 ticks after a discontinuity are reported apart.

## 8. The registrar: retention bounded (PR 3)

### 8.1 Requests

- **Per actor**: a watermark `W` (every id ≤ `W` is retired or was never admitted, and none is pending), the retained
  requests (each pending, or decided with its admission and terminal **in one row**), and `max_admitted`.
- **Admission** of id `i`: `i ≤ W` → `UC_RETIRED` (13; no outcome is known; the caller reconciles from state and must
  not assume success); `i` retained → the retry rule (the same request: its original admission; else `UC_INVALID`);
  otherwise a new request. Ids need not arrive in order (deferred requests). An actor with 128 retained rows is refused
  `UC_FULL`.
- **Retirement**, on every registrar advance, in id order per actor: the lowest retained row is retired (its whole row
  removed at once) when it is decided and either `decided_tick + 1,200 ≤ tick` or the actor has more than 64 decided
  rows; it stops at the first row that is pending or neither condition holds. `W` becomes the retired id. So a pending
  id is never below `W`, and holes below `W` answer `UC_RETIRED`.
- **The retry guarantee.** A retry of a decided request returns its original outcome while the request is retained,
  which is at least until `decided_tick + 1,200` unless 64 newer decided requests of the same actor are retained.
  The game's retries fall inside both: acknowledgement retries within a frame, the 0.5 s release retry and 2 s seat
  reconciliation, at most a handful of requests in flight per actor.
- **Detach and reattach** keep the actor's row; retirement continues while detached; `stop` cancels pending requests
  (they become decided, cancelled).

### 8.2 Fixed caps and the byte bound

| Structure | Container | Cap | At the cap |
|---|---|---|---|
| actors (watermark, `max_admitted`, pose, previous-generation cursor) | `BTreeMap<u64, ActorRow>` | 1,024 | attach refused `UC_FULL` |
| request rows (admission, request and terminal in one row, no heap inside) | `BTreeMap<(u64, u64), RequestRow>` | 128 per actor (64 decided + 64 pending), so 131,072 | new request `UC_FULL` |
| queued undelivered requests (all actors) | `sync_channel(128)` and a `VecDeque` reserved at 128 at creation | 128 (`UC_QUEUE_CAPACITY`) | `UC_FULL` |
| lease rows (all kinds; no heap inside) | `BTreeMap<ResourceKey, Lease>` | 65,536 | claim or set `UC_FULL`; rows of retired incarnations reclaimed (§6.1) |
| seat-catalog rows | `BTreeMap<ResourceKey, Seat>` | 65,536 | registration refused; reclaimed with their incarnation |
| ring per actor | `VecDeque<UcWalkSample>` reserved at 32 at creation, never grown | 32 | oldest dropped |
| retired incarnations awaiting held rows | `BTreeMap<(u64, u32), u32>` | 65,536 | the host's `Destroy` is refused while full (counted) |

Non-incarnation lease rows (pads, Garage, contact groups) are never reclaimed, because forgetting their epoch would
break fencing; they count against the lease cap.

**`bound_bytes` is derived, not estimated** (finding r2-9). It is a `const` computed in code from `size_of` and the
caps, conservatively:
- a `BTreeMap` of at most `N` entries: std's B-tree keeps every node except the root at least `B − 1 = 5` entries
  full, so it holds at most `⌊N ÷ 5⌋ + 1` nodes, each at most `size_of` of an internal node (`8 + 2 + 2 + 11 · size_of(K)
  + 11 · size_of(V)` padded, plus 12 edge pointers) plus 32 bytes of allocator overhead;
- each reserved buffer: its capacity times its element size, plus 32 bytes; the channel: its 128 slots;
- the sums over the table, plus the `Registrar`'s own struct.
That std's B-tree has `B = 6` is not a stable API, so a test pins the derivation instead of trusting it: under a
counting global allocator, every structure filled to its cap, then emptied and refilled in adversarial orders
(ascending, descending, interleaved), keeps the registrar's live bytes at or below `bound_bytes`; the hour test (§8.3)
runs under the same allocator and checks the same at every tick. A toolchain whose B-tree breaks the derivation fails
those tests. With the caps above `bound_bytes` is about 70 MB (reported exactly by the test); `/grants/state` reports
it, the live counts and the process's private bytes (the last is informational, not the proof).

### 8.3 Proof

A Rust test runs 216,000 ticks (an hour) with 64 actors attaching, detaching and reattaching, 500 ship incarnations
created and destroyed (`retire_incarnation`) with seats, doors and lifts claimed, set and held across destroys,
delayed lower ids, more than 64 decisions inside one window, pilot seats claimed, renewed, expired and released late
across re-creation, retries on both sides of each boundary and samples every
tick, under the counting allocator: every count stays within its cap and the live bytes within `bound_bytes`; retries
inside the guarantee return the original outcome, outside it
`UC_RETIRED`; every non-retry outcome equals a reference registrar without retirement or caps (where no cap refused);
a write to a retired incarnation's key never changes a live incarnation's row. The in-game hour run is §11 PR 4.

## 9. Unreal (PR 4)

### 9.1 Prerequisites and ownership

PR 4 starts after F9's session-content and identity parts have merged: the game's session created with the scenario
bundle, and placed ships created by `Create` with `(id, generation)` stamped (F1 brief §6). F8 does not implement
them. F9 also owns the game's use of the incarnation keys (F1 §6 "Registrar fencing") and its exit tests; F8 PR 3
supplies the registrar's keyed kinds (§6.1) that F9 needs, and whichever of F9's PR and F8's PR 3 lands second rebases.
F11's walk-out on the route uses F8's PR 4 with F9's route session. The viewer (no `ucsim`) keeps CharacterMovement.

### 9.2 The walker driver and first person

- **Extension point** `ISCWalkerDriver` (`plugins/SCBridge/Source/SCBridge/Public/SCWalkerDriver.h`, Runtime module, no
  game dependency): with a driver installed, `ASCFirstPersonCharacter` sets CharacterMovement to `MOVE_None`, makes its
  capsule query-only, and takes its transform from the driver each frame.
- **The game's driver** (`game/Source/UnrealCitizen/Private/Sim/UCWalkerDriver.cpp`) creates the walker at scenario
  start at the scenario's player start pose (data; `UC_CREATE` kind 3, then `Place` at that pose on a respawn); sends
  one `UC_WALK` per frame (the camera's yaw converted into the walker's current frame as the facing, move axes, gait
  from the keys with the actor's default, the jump sequence, crouch, the use key's `MountLadder` when the aimed
  ladder is not auto-mountable; hold 6 ticks; the next admissible tick); in scripted runs (`/sim/walk`) it submits
  the script's tick-stamped intents for their stated ticks instead, independent of the frame rate; and presents the
  walker: its frame resolved to the ship actor or the
  environment level, the feet interpolated between the two latest published ticks (≤ one tick behind), the facing on
  the body, the camera at the stance's `viewOffset` (or the body's camera joint, as today) with mouse pitch and yaw
  applied directly to the camera.
- Retired in the game under the driver: the CMC walking profile, `FindCapsuleSpot` and `ResolveSpawn` as sources of
  positions (only automation teleports, as explicit test inputs, use them), fall recovery (none: §6.1), the noclip
  offer (a debug `Place`), the door sensors' orders for sensor-driven apertures and the lift's own state machine.

### 9.3 Lifts and doors under the driver

- **Lifts.** A press of a lift button or a floor-panel stop claims the `Lift` grant if needed (as today) and sends
  `UC_LIFT_CALL` for that stop at once: the press is the intent. `FSCLift`'s queue, door choreography and profile are
  not used: the carriage, its gate, landing doors and gateway hatch are presented from `UcLiftState` and `UcAperture`,
  the effect triggers (`Start`, `RampUp`, `FullSpeed`, `RampDown`, `Stop`) and sounds follow the published phase and
  leg. The holder's game still publishes the canonical lift state to the registrar's lift value for N5b's followers
  (presentation only). The viewer keeps `FSCLift` as it is.
- **Doors.** Sensor-driven and lift-bound apertures are presented from `UcAperture`; other doors as today (the
  registrar), and the rules follow them through `UC_APERTURE`.

### 9.4 Ladders and seats

- The ladder runtime no longer decides to mount: auto-mount is the rules' (§6.5), the use key sends `MountLadder` for
  other ladders; while the walker is in Transition or Ladder mode it plays the clips the descriptor names on the body
  mesh, warped onto its endpoints and timing; it no longer moves the actor or changes movement modes.
- The seat runtime claims on the use key and releases on the use key at once (§6.4); it plays its clips inside the
  published descriptors (enter: the enter clip; exit: Deselect, Deploy and the exit clip); SeatPending is shown with
  "Seat unavailable" until the player's next use releases; SeatHold as seated with its blocked-exit message.

### 9.5 Doors and mapping

Door rigs map to pack apertures by the contact gate's rule (`UCContactGateTests.cpp` `MapDoors`: a clip aperture by
owner and fragment, else the placement entity's name, else the nearest closed-collision centre within 25 cm), promoted
to the game at ship placement; ladders and lifts map by entity id (§3.2), seats by their pose id. A mapped rig uses the
incarnation key (§6.1). An aperture with no mapped rig stays at its initial state. The C2's 17 apertures without an
Unreal door and six doors without an aperture (WP-N6) are listed in the verification record; PR 2's reachability test
shows whether any blocks an automation route, and one that does is fixed in the writer or the mapping, never by an
exception in the rules.

### 9.6 The grant subsystem, routes and tests

- `UC_POSE` samples stop (`uc.Grants.PoseEveryTicks` retired); the host posts samples.
- `/grants/state` gains §8.2's counts and `bound_bytes`; `/sim/walker` returns the walker's publication, sample
  counters and the observer's statistics; `/sim/walk` drives scripted input; `/sim/log` exports the session's
  command log (system commands included) for replay.
- Automation: `UnrealCitizen.Walk.{Create, Input, Place, Lift, Ladder, Seat, Door, Sensor, FrameSwitch, Observer,
  Replay, Independence, Golem}`;
  the viewer's `SCBridge.{Lift, Doors, Seat, FirstPerson}.*` stay green (CMC).

## 10. Determinism and arithmetic

### 10.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F8-1 | DataCore `f32` → µm, µm/s, ppm, µdeg; clip durations → ticks | prep | half away from the exact value; durations up | §3.4 |
| F8-2 | angle tests by cosine (walkability, ladder approach and facing) | session creation, per query through rotated links, at a mount | binary64 comparison | — |
| F8-3 | facing → `(cos ψ, sin ψ)` ppm; yaw quaternion `(0, 0, sin ψ/2, cos ψ/2) · 2³⁰` | per facing change | half away; F4 row 8's canonical sign | unit scale |
| F8-4 | direction normalisation; `v_des` | stage 3 | `isqrt` up; truncate | `|v_des| ≤ 6 · 10⁹` |
| F8-5 | inertia step `(v_des − u) · k ÷ (6 · 10⁷)` | stage 3, grounded | half away | `|v_des − u| ≤ 2⁴¹`, `k ≤ 6 · 10⁷`: product < 2⁶⁸ |
| F8-6 | `v_j = 60 · ⌊√(2 |g_z| h)⌋` | at a jump | floor | `|g_z| ≤ 2³¹`, `h ≤ 2²¹` µm: radicand < 2⁵³, `v_j < 2³³` |
| F8-7 | a point, displacement or direction carried across a link for a query | per query | F4 row 9 | F4's link bounds; refusal: no move (§4.4) |
| F8-8 | hit normal → ppm | per hit | half away | unit scale |
| F8-9 | a sweep's move `⌊t' · d_i⌋` | stage 3 | toward zero | `|move| ≤ |d_i| ≤ 2⁴¹` |
| F8-10 | slide `x − n (x · n) ÷ 10¹²` | stage 3 | half away | `|x| ≤ 2⁴¹`: products < 2⁸² |
| F8-11 | the feet at the probe sphere's lowest point | stage 3 | nearest s-unit, half away | within the probe's span (≤ 4 m) |
| F8-12 | facing re-projection `atan2` → µdeg | at a relocation | half away, mod 360° | — |
| F8-13 | lift offset `s(n)` | per lift per tick | floor (rising pieces), ceiling in the subtracted falling piece | `L < 2⁵⁴`, `n ≤ 2²⁰`: products < 2⁹⁵ |
| F8-14 | ladder target `speed · rise · 60 ÷ travel` v-units, step `accel · rise ÷ travel`, sprint scale `÷ 10⁶`; `rate += clamp(target − rate, ±step)` | targets once per ladder; the clamp per tick | half away; the clamp exact | admitted operands (§3.4): products < 2⁸⁰ |
| F8-15 | transition position and facing | Transition mode | floor | `|p1 − p0| ≤ T_MAX < 2³⁶` per axis, `n ≤ 2¹⁶`: < 2⁵² |
| F8-16 | sample velocity → mm/s; position → floor mm | per sample (non-canonical) | half away; floor | saturating `i32` (never reached) |

### 10.2 Bounds and overflow policy

Every operand is bounded by admission (§3.4), by state invariants, or by saturation, and no product leaves `i128`:
- **Walker velocity and support velocity**: saturating at ±2⁴⁰ v-units per axis at every update (§4.3); `Create`
  denies, restore refuses and a relocation is refused beyond it (§5.2). A long fall reaches the bound and stays (a
  numeric terminal speed, Declared; no drag in the data).
- **Positions**: F4's admitted range, saturating in motion, checked at `Create`, `Place`, relocation and restore.
- **Per-tick quantities**, each bounded (finding r2-3 and its sweep):

  | Quantity per tick | Bound | From |
  |---|---|---|
  | motor displacement `d = vel` | `≤ 2⁴⁰` per axis | velocity saturation |
  | collide-and-slide moves | `≤ |d|` | F8-9 |
  | vertical adjustment of the feet | `≤ g + s ≤ 2 m + 2⁴⁰` | §4.6, leg gap ≤ 2 m |
  | transition step (and its `vel`) | `≤ T_MAX = 16 m < 2³⁶` per axis | §6.6's reach check |
  | ladder step (`rate`) | `≤ 1.2 · 10¹⁰` v-units | `ρ ≤ 2 m`, speeds ≤ 100 rungs/s, sprint ≤ 2 |
  | carriage step | `≤ 60 v ≤ 6 · 10⁹` | §6.3 |
  | support velocity | `≤ 2⁴⁰` per axis, else the move is refused | §4.6 |
  | relocation velocity | `≤ 2⁴⁰` per axis, else refused | §5.2 |
  | feet change in one tick, all causes | `< 2⁴²` s-units per axis | the sum above |

  So the samples' dead-reckoning error over at most two ticks is below `2⁴⁴` and its square below `2⁸⁸` (§7.5), and
  every state the motor writes passes restore's checks.
- **Divisors**, each with an admitted or structural lower bound: `6 · 10⁷` and `10¹²` (constants); `⌈√(f² + r²)⌉`
  only when `f² + r² > 10¹²`; the lift's `v ≥ 1`, `E ≥ 1`, `n_r ≥ 1`, `D ≥ 1` (§6.3, `L ≥ 1 mm` from strictly
  monotone stops); the ladder's `travel ≥ 10⁵` ppm (§3.4); a transition's `D ≥ 1`; the skin's `|d_i| > 0` (a zero
  displacement is not swept, §4.5); clip durations' frame rate and `DoorAnimationSpeed` > 0 (the writer refuses
  them); face normals' `|n| > 0` (degenerate triangles dropped); the observer's sample tick difference ≥ 1 (cursor
  order).
- **Gravity**: F5's ≤ 2³¹ µm/s² after rotation.
- **Ladders, lifts, transitions, jump**: the admitted ranges of §3.4 and the rows above.
- **Tests** at every bound, on both targets: speeds at 10⁸ µm/s with scale 10⁶, `inertia` at 0, 30/s and 60/s, a
  walker at ±2⁴⁰ v-units in a corner, positions at F4's admitted extremes, the longest admitted lift leg (`N = 2²⁰`),
  the 2 m jump at 2³¹ µm/s², transitions of exactly `T_MAX` and `T_MAX + 1` s-units with `D = 1`, ladders at
  `animationTravelDistance` 0 (refused), 10⁵ and 10⁸ ppm and `ρ` at 2 m and one µm above, and refusals one unit beyond
  each bound.

### 10.3 Floating point

Everything that enters state is exact integer, F4's quantised arithmetic, or these `f64` paths, each quantised once:
the narrow phase, `in_grid` and segment–triangle distances (binary64 from rebased integers; `libm::sqrt`); the angle
tests; `cos`/`sin` of the facing and `atan2`. The canonical build's no-FMA contract covers them. **Witnesses**
(`scripts/check_determinism.ps1`, a `walk` line each): 1,000 seeded casts (fractions and normals as bits); a 10-minute
C2 walk (state hash every 600 ticks); a jump; a stair climb; a ramp crossing; a lift ride; a ladder; a seat entry and
exit; a frame switch both ways; a BVH build digest per section.

## 11. Tests and exit checks

### PR 1 — data
- The archive test (§3.5) on LIVE `4.10.201.48085`, every §3.1 value and the five GUIDs printed.
- Codec round trips; refusal at each admission bound with the field named; a ship without `interior` and a walker
  without `actor` refused; an older bundle refused before play.
- Prep writes the packs for `c2_hangar`, `golem_showcase` and `phase1_route`; `scenario-verify` passes; digests equal
  on both targets.

### PR 2 — the motor and the ship states (synthetic packs in `uc-pack`'s fixtures; real packs in ignored tests)
- **Speeds.** Each gait and direction reaches `v_des` exactly and within three ticks to 1 %: forward sprint
  432,000,000 v-units, strafe at RunFast 251,100,000, crouched forward RunFast 138,000,000; stopping likewise.
- **Jump.** The §4.3 witness tick by tick (takeoff, 20 rising ticks, 1,894,609,200 s-units, landing); the sequence
  consumed when airborne, without `useJump`, at `g_z ≥ 0`, so a held press never fires on landing; a jump from a
  carriage rising at a known rate (the takeoff moves `w + v_j`).
- **Steps and ledges.** A step of 589,999 µm climbed, 590,001 µm blocked (Stand); 349,999 / 350,001 µm crouched; a
  0.2 m staircase up and down at RunFast without leaving the ground; a 0.6 m drop falls and lands; a step under a
  ceiling too low for the capsule is not climbed; an overhang above the step top; a 0.2 m ledge supports, a 0.1 m wide
  one beside a drop is found by the probe and the capsule clears.
- **Slopes.** Synthetic actor sections with `maxClimbAngle` 30°, 50° and 70°: ramps one integer step either side of
  each are walkable or not; flat → ramp → flat transitions; a ramp edge; an airborne walker slides down a steep face;
  a low ceiling over a ramp.
- **Collision.** Walls at every heading, corners; after every tick, an independent exact distance check: no point of
  the capsule closer than the skin minus 10⁻⁶ mm to a triangle outside its overlap set.
- **Overlap.** A capsule whose axis crosses a triangle, and one inside a closed door's slab (both faces intersected):
  it leaves in either direction along the normal, moves along it, and passes through (the declared consequence); the
  overlap set is the same whatever the requested motion; once clear, the triangles block again; a door closing on a
  walker, a carriage arriving onto one, a `Place` into a wall.
- **Narrow and broad phase** against the oracle and brute force (§4.5).
- **Stances.** Stand → Crouch refused where the wider crouched capsule does not fit, Crouch → Stand under a low ceiling.
- **Gravity.** A walker in a ship frame with a −9.81 grid stands in deep space; without a grid it floats; in a rolled
  ship with its own grid it stands on the deck; zero and tilted gravity (§4.8).
- **Relocation and crossings.** 20 crossings down and up a synthetic ramp: exactly 20 relocations, one membership
  increment each; a walker on the boundary for 3,600 ticks: none; a parent ship at 500 m/s rolling at 5°/s: the
  frame-local walk bit-identical to the stationary one; stepping out of a ship yawing at 30°/s: the point velocity
  includes `Ω × r`, `angular` stays zero, facing re-projected; an exhausted membership epoch refuses the crossing and
  `Place`; a refused carry stops the move; restore at each boundary.
- **Stale epochs.** Inputs for the old membership after a crossing and after a `Place`: all `STALE`.
- **Apertures and sensors.** A closed aperture blocks; after `UC_APERTURE` open it blocks through `since + open_ticks −
  1` and passes from `since + open_ticks`; closing blocks at once; an older epoch is a no-op; `locked` overrides a
  sensor; a walker entering a sensor box opens its door from the next tick's demand and it closes `exit_delay` ticks
  after the walker leaves.
- **Lifts.** The plan: `s(0) = 0`, `s(N) = L`, monotone, the peak and acceleration bounds of §6.3 for every tick of
  every C2 leg and of corner cases (`L` of one millimetre, odd and even `N`, `n_c = 0` and large, the longest admitted
  leg) against an exact rational oracle. The phase machine on the C2: calls queued and refused for each reason; Closing
  → Gateway (the belly hatch for the ground stop) → departure → Moving → Opening → Dwell → Idle with every `until` from
  data; the nearest-in-direction choice; a walker in the path holds departure until it moves; a holder change mid-leg
  leaves the leg and the queue; restore in every phase replays equally.
- **Riders.** A rider's feet follow the carriage and arrive standing; a jump from the rising carriage; a rider at the
  ground stop relocates to the hangar frame with its support velocity converted, on a ship at rest, translating at
  2 m/s and yawing at 10°/s: its velocity relative to the support is unchanged across the relocation and the next
  probe; a walker on a moving ship's exterior from the hangar frame is carried.
- **Real packs (ignored, at prep).** The C2: the N4 corridor loop (39 laps, gait changes, a jump per lap); the ramp
  crossings in `c2_hangar`; reachability of every automation waypoint (lift doors, ladder foot and top, the pilot seat's
  entry, the ramp) with scripted door and lift calls. **The Golem** on the Lorville pad of the route bundle: the path
  from its pilot seat's exit end to the hangar floor, through its own geometry, with the frame switch into the hangar.
- **ABI, checkpoint, corpus.** v3.3 and v3.4 callers; mixed coverage refused; the golden encoding; malformed-field
  refusals (§2.4); new model-independent cases (`walk-*`: flat, stairs, slope, jump, wall, frame switch, place,
  aperture, lift); `check_determinism.ps1` equal on both targets.
- **Bounds** (§10.2) on both targets.
- **Cost.** µs per walker-tick (release, Windows and Arch), 1,000 walkers on the C2 pack in the hold and the hangar,
  walking and turning, p99, against **25 µs** (Declared from the crowd cap of 32 per hub: 0.8 ms of a 16.7 ms tick);
  BVH build time and memory. A miss is reported and investigated before PR 3.

### PR 3 — traversal and the registrar
- **Seats.** Claim → SeatPending → Transition → Seated; release → exit Transition over the exit sequence; expiry
  likewise; an exit blocked by geometry → SeatHold until cleared; a claim for a destroyed or re-created incarnation,
  absent content, a refused link, an exhausted epoch and a walker 4 m plus one s-unit away: pending, never bypassed,
  resolved by release; a new target mid-transition.
- **Transitions.** `|p1 − p0|` of exactly `T_MAX` per axis with `D = 1` accepted (velocity `T_MAX`, restore accepts
  it, the sample proof holds), `T_MAX + 1` refused, on both targets.
- **Ladders.** The C2 ladder (7.25 m, right-only exit): auto-mount by the rules when walking toward it inside the
  radius, not when walking past or away, not within the remount delay; `MountLadder` accepted and refused (outside the
  radius, wrong approach, facing away); climb at the scaled rates; top dismount right; a blocked dismount stays; down
  again; admission at `animationTravelDistance` 0, 10⁵, 10⁸ ppm and `ρ` above 2 m.
- **Latest state and its guarantee** (§6.1). For skipped reads (1 to 600 ticks), delayed delivery, a lift holder
  handoff during a leg, a seat claimed and released between two reads, a door closed while a walker crosses it, and
  restore: the bound session equals an unbound session fed the same system commands at the ticks the bound one applied
  them (state hashes every tick); and each item-3 consequence is asserted on positions and modes (the walker that missed
  a claim and release is where it was, walking, two epochs on; the door crossing differs exactly as the lag allows).
- **Incarnation keys.** A ship re-created while its pilot seat (with flight control), another seat, a door and a lift
  are held: the new incarnation's resources are free and its pilot seat can be claimed; delayed old-incarnation claims,
  writes, renewals and releases change nothing it reads; the old pilot seat's expiry releases only the old flight
  control; `UC_PILOT` for the new incarnation reads only its key; `retire_incarnation` reclaims the old rows.
- **Samples and ring.** The rate rule's cases (the 3-tick floor, every change kind, 25 mm exactly and beyond); cursor
  order, stale drops, `gap`, busy retries; a walker destroyed and re-created with a slow observer whose cursor is in the
  old generation (no gap when it had the old generation's last sample, a gap otherwise, a discontinuity either way);
  `UC_POSE` refused under `UC_CAP_WALK`.
- **Observer.** Through the ring with channel A, over the scripted C2 traversals (corridor loop, ramp switch both ways,
  lift both ways, ladder up and down, seat in and out): **maximum error ≤ 50 mm** on continuous traversal, per
  traversal p50/p99/max; channel B for the stale and gap counters; a moving-frame case (a walker stepping off a
  slowly moving ship) for the velocity conversion.
- **Retention.** §8.3; the arbitration corpus re-baselined for the retired `UC_POSE` samples and the new keys, each
  change reviewed with the rule change (WP-N2).

### PR 4 — Unreal (F0's exit check; `viewer/verification/WP-F8.md`)
- **Automation green** on `c2_hangar`: door (rear ramp closed, opened, walked through), a sensor door walked through,
  lift (hold call, Top Deck, ride, walk out; and the ground stop through the belly hatch), ladder (walk-in auto-mount at
  the foot, climb, top exit), seat (enter the pilot seat, stand up, floor contact), driven by the RPC routes and
  `walk-spike.ps1`'s traversal checks ported to the driver; end positions recorded as N4 did; the viewer's suites green.
- **Golem walk-out on the route** (`phase1_route`, the Golem placed landed on the Lorville pad until F11 flies it
  there): seat, stand up, walk out through the Golem's own exit to the hangar floor; the frame switch Golem → hangar
  with zero stale applications.
- **Frame switch.** 20 ramp crossings: 20 relocations, 20 increments, **0 stale applications** (§5.4's measure), no
  duplicate or missed crossing.
- **Observer.** The Rust observer on the game's ring with channel A during the automation and a 10-minute corridor
  loop: **≤ 50 mm** maximum on continuous traversal.
- **Replay.** The session's exported command log, replayed offline by `uc-bot`, reproduces every live state hash.
- **Independence through the live path** (finding r2-10). The automation's intents are scripted with their ticks
  (`/sim/walk`, the lift calls, door orders, seat use) and sent through the live driver, grant subsystem and host —
  not replayed from a log — in four runs: 60 fps, a fixed 30 fps, 60 fps with Unreal's walking collision and its door
  and lift-path checks disabled, and 60 fps with the door, lift and seat clips played at half speed. The canonical
  state hashes of the four runs are equal at every tick, with the registrar delay fixed and no skipped reads (the
  read lag is asserted zero); any difference fails the test and names the first differing command.
- **Registrar read lag.** Over the automation and the hour run: p99 ≤ 1 tick, max ≤ 6 ticks (§6.1 item 2).
- **Registrar over an hour.** Scripted play (the corridor loop; a door and a lift cycle every minute; the seat every
  five minutes with renewals) plus a second PIE client attaching and detaching every ten minutes and a Garage ship
  re-created every five: `/grants/state` every minute; every count within §8.2's caps, the retained counts flat after
  the first 20 s. The byte bound itself is proved by §8.2's allocator tests; the run's private bytes are reported.
- **Cost and feel.** The driver's game-thread cost (≤ 1 ms p99), input-to-display latency; the owner walks the C2
  (§13 Q3).

## 12. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance | Disposition |
|---|---|---|---|
| Walking samples (re-sets the deferred row) | `UcWalkSample` 112 B; ≥ 20 Hz, on any epoch, mode, stance or discontinuity change and when dead reckoning is off by > 25 mm; ≤ 60 Hz; velocity in mm/s; a 32-sample ring per actor with `seq` and gaps | **Declared** (N4's velocity recommendation) | adopt for Phase 1; re-measured against the uplink in Phase 2 |
| Registrar retention (re-sets the deferred row) | watermark retirement after 1,200 ticks or beyond 64 decided per actor; `UC_RETIRED`; §8.2's caps (1,024 actors, 128 rows each, 65,536 leases and seats); incarnation reclamation; `bound_bytes` derived from the containers and pinned by allocator tests | **Declared** | adopt for the test registrar; `persistd` replaces it in Phase 2 |
| Incarnation keys | `(kind, ship, generation, ordinal)` exact for seats, doors, lifts and flight control (the pilot seat's incarnation); `UcGrantCommand` and `UcSeatSpec` v3.4; WP-F4's `pilot_floor` retired | **Declared** (F1 §6's requirement) | adopt |
| Registrar latest state and its guarantee | system commands from the latest state when read; replay exact; lag one tick plus skipped reads (p99 ≤ 1, max ≤ 6 ticks measured); no reconstruction of missed states | **Declared** | adopt for Phase 1; Phase 2's ordered transport revisits |
| Intents only | Unreal sends walk input, ladder mounts, `Place`, lift calls and registrar requests; every timing and geometry decision is the rules' | **Declared** (amends §3's boundary statement) | adopt |
| Walker stances | first matching rows for Stand (`Stand_NoWeapon`), StandArmed, Crouch, Ladder, Seated; unarmed in Phase 1 | values **Sourced** (`sub_142f32530`); selection **Declared** | pending owner Q2 |
| Capsule reading | radius `size[0]`, half-segment `size[2]`, centre `heightCollider`; extents in record order; `size[1]`, `pivot` unused | names **Sourced** (`sub_145b86550`, `sub_145a0aa40`); reading **Declared** | adopt; revisit on an in-game capture |
| Leg gap and steps | `g = hc − h − r` (590 / 350 mm) is the step-up and snap-down height; swept vertical adjustment | **Declared** | pending owner Q3 (feel) |
| Ground probe | sphere of radius `min(spread) ÷ 2`, from `feet + g` to `feet − s` | **Declared** | adopt |
| Walkable slope | the actor's `maxClimbAngle` per triangle; `minFallAngle`, `minSlideAngle` unused | value **Sourced** (`sub_145b7d3b0`); test **Declared** | adopt |
| Velocity law | grounded exponential approach at `inertiaAccel`/`inertia` (50/s), jump inherits the support, gravity from the next tick; airborne gravity only; ±2⁴⁰ v-unit saturation | rates **Sourced**; law **Declared** | pending owner Q3 |
| Gaits and scales | six gaits, default `FastRun`; direction classes; zero-speed fallback; slope scale 0 required | values **Sourced**; selection **Declared** | adopt |
| Jump | `√(2 |g_z| jumpHeight)`, sequence-consumed, Stand or Crouch, `g_z < 0` | height **Sourced**; law **Declared** | adopt |
| Skin, slides, failed carries, overlap set | 1 mm; 4 iterations; a refused carry stops the move; triangles intersected at a sweep's start are left out of it, whatever the motion | **Declared** | adopt |
| Support velocity | the support point's velocity carried into the walker's frame through the member's links | **Declared** (F4's link algebra) | adopt |
| Walk input | hold 1–60; fenced by frame, membership, pose epoch; move survives a crossing, facing does not | **Declared** | adopt |
| Walker order and authority | walkers after ships and carriages; stepped only in their actor's session; no walker–walker contact | **Declared** | Phase 2 revisits with networking |
| Walker relocation and membership | point velocity, `angular` 0, facing re-projected, one checked increment; enter on touch, leave when outside by `r` | **Declared** | adopt |
| Ship grid gravity | a ship frame's own nonzero, non-inheriting grid gravity over the whole frame (amends WP-F5 §3.1) | value **Sourced** (`sub_142785270`, `sub_142987550`); extent **Declared** | adopt |
| Zero and tilted gravity | `g_z ≥ 0`: airborne, no probe; tilted: upright capsule, horizontal part ignored when grounded | **Declared** | adopt (no route case) |
| Apertures and sensors | effective target = registrar target or an unlocked rules demand; open collision only from `since + open_ticks`; closed at once; sensors by capsule AABB with their exit delay; environment apertures fixed | durations, sensor boxes and delays **Sourced/Read**; timing **Declared** | adopt |
| Lift plan and phase machine | the discrete trapezoid (§6.3); the rules' queue (5), nearest-in-direction choice, door and gateway phases, `OpenWaitTime` dwell, departure check; `QueueWaitTime` and `IdlingPeriod` unused; straight shafts; riders by support; no pushing; no cross-session riding | `MaxSpeed`, `EasingDistance`, `OpenWaitTime` **Sourced**; logic and shape **Read**; the rest **Declared** | adopt |
| Seats | claim and release on the use key; SeatPending until resolvable within 4 m; SeatHold on a blocked exit; linear transitions over the enter clip and the exit sequence | durations, endpoints **Read**; the rest **Declared** | adopt |
| Ladders | `SCLadderRuntime`'s reading, the sprint scales; auto-mount by the rules; `animationTravelDistance` and `ρ` bounds; clearance-checked dismounts; subset | **Read** / **Declared** | adopt |
| Transition reach | `T_MAX` = 16 m per axis; a longer transition does not start | **Declared** | adopt |
| `Place` | a relocation with one increment and a discontinuity | **Declared** | adopt for Phase 1; cheat checks in Phase 3 |
| Walker admission and session limits | §3.4; 65,536 aperture and 4,096 lift states | **Declared** | provisional → Phase 3 (as F1's limits) |
| Broad phase | median-split BVH, ≤ 8 per leaf, ≤ 2²⁰ triangles per section | **Declared** (outcome-neutral) | adopt |
| ABI v3.4, encoding 5, checkpoint v7 | commands 22–26 (`UC_WALK`, `UC_SEATING`, `UC_APERTURE`, `UC_LIFT_HOLDER`, `UC_LIFT_CALL`), `UcWalker` 176 B, `UcLiftState` 80 B, `UcAperture` 40 B, `UcWalkSample` 112 B with a `(generation, seq u64)` cursor; ship grant kinds 9–12; `RULES_VERSION` 5 | **Declared** | adopt |
| Rounding | rows F8-1 to F8-16 | **Declared** | adopt |
| Verification | observer: 200 ms delay, Hermite, channels A and B; 50 mm; 25 µs p99 per walker-tick | verification only | — |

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

## 14. What stays Declared

| Item | § | Trigger | Consequence | Test (§11) |
|---|---|---|---|---|
| Capsule reading; `size[1]`, `pivot` unused | 3.1.2 | the client reads them otherwise | another capsule; the crouched one most exposed | PR 1 archive values; PR 2 stances |
| Leg gap as step height, swept adjustment | 4.6 | the client steps lower (no step field) | climbs up to 590 mm where the client might not | PR 2 steps and ledges |
| Ground probe sphere and snap | 4.6 | the client's spread probes differ | edge and ledge support differ at the margin | PR 2 ledges |
| Inertia law | 4.3 | the client's step differs | acceleration curve differs within ~50 ms | PR 2 speeds |
| Jump law, takeoff without gravity | 4.3 | the client integrates otherwise | 526 mm apex at 1 g | PR 2 jump |
| No air control or drag; velocity saturation | 4.3, 10.2 | the client's tuning; a long fall | no steering in the air; a numeric terminal speed | PR 2 jump, bounds |
| Zero and tilted gravity | 4.8 | a walker in zero-g or tilted gravity | floats; upright capsule | PR 2 gravity |
| Unarmed stances | 3.1.1 | a drawn weapon | the capsule centre stays at 1.10 m instead of the armed row's 1.05 m (same 0.36 m radius) | PR 1 (StandArmed extracted) |
| Walker order, authority, no walker contact | 2.1, 4.1 | crowds; another session's walker | walkers pass through each other; no shared walking state between sessions | PR 2 order swap; PR 4 replay |
| Failed carries stop the move | 4.4, 4.6 | a link refusing a query or support carry | the walker stands still that tick (counted) | PR 2 relocation |
| Overlap set | 4.5 | a door closing on a walker, a carriage arriving onto one, a `Place` into geometry | it is never stranded; it may also pass through what it intersects | PR 2 overlap |
| Support velocity carried into the walker's frame | 4.6 | a support on a moving ship seen from outside its frame | carried by the ship's point velocity (curvature within a tick ignored) | PR 2 riders |
| Latest registrar state, no reconstruction | 6.1 | skipped or late reads | effects later by the lag; a claim and release missed together leave the walker walking where it was | PR 3 latest state; PR 4 read lag |
| Intents only; no fall recovery | 6.1 | the game's former checks and timers | the presentation cannot change outcomes; a fallen walker stays | PR 4 independence |
| Relocation: `angular` 0, facing re-projection | 5.2 | leaving a rotating ship | no inherited spin | PR 2 relocation |
| Membership band, one crossing per tick | 5.2 | a walker on a grid boundary | no chatter | PR 2 crossings |
| Latched move across a crossing | 4.2, 5.4 | every ramp crossing | up to 6 ticks of movement with the carried facing | PR 2, PR 4 frame switch |
| `Place` | 4.10 | spawns, teleports | a discontinuity; old commands stale | PR 2 stale epochs |
| Aperture timing; sensor boxes by AABB; hangar doors fixed | 6.2 | a door mid-clip; a capsule near a sensor's corner; a hangar door | closed while moving; a sensor may trigger up to the AABB's slack early; hangar doors as authored | PR 2 apertures and sensors |
| Lift phase machine and plan, no batching, riders, no pushing, no cross-session riding | 6.3 | the client's ramp and batching; a walker in the path; two clients | timing differs from the client's by the plan and the missing batch wait; departure waits for a clear path | PR 2 lifts |
| SeatPending (4 m reach), SeatHold, linear transitions, no automatic release | 6.4, 6.6 | unresolvable or distant seats; blocked exits; clips | held in place until the player's release; observers see lines | PR 3 seats |
| Transition reach `T_MAX` | 6.6 | an endpoint pair beyond 16 m | the transition does not start | PR 3 transitions |
| Ladder subset, auto-mount rule, clearance-checked dismounts | 6.5 | jump-off, slide, mid-ladder exit; walking past a ladder | not available; no mount without a move toward it | PR 3 ladders |
| Sample rate, ring, dropped samples | 7.5 | busy registrar; slow observers; re-creation | gaps visible by the cursor; ≤ 6.7 kB/s | PR 3 samples |
| Retention and caps | 8 | a retry after the window; churn beyond caps | `UC_RETIRED`; `UC_FULL` | PR 3 retention |
| Unused fields (`Mass`, `maxVelGround`, `timeImpulseRecover`, `minFallAngle`, `minSlideAngle`, `size[1]`, `pivot`) | 3.1 | a later package needs them | carried and validated, no effect | PR 1 archive |

## 15. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kinds 7 `actor` and 8 `interior`; requirements; `scenario-verify`; `actor-pack` |
| 1 | `WP-F0-phase1-plan.md` "Required sections", row F8 | a ship requires `interior`, a walker `actor`; F8's scope includes the sections |
| 1–3 | `docs/04-persistent-universe.md` §4 | each PR's rows of §12 |
| 2 | `WP-F1-entity-registry.md` §1, §3, §4 | `Kind::Walker`; encoding 5, checkpoint v7; ABI v3.4 (`UC_CAP_WALK`, commands 22, 24–26, the walker create, `UcWalker`, `UcLiftState`, `UcAperture`); `UC_LIFT_CALL`'s tagged results (extends WP-F6 §8.1's rule) |
| 2 | `WP-F5-gravity-atmosphere.md` §3.1 | the ship-frame grid row |
| 2 | `docs/04-persistent-universe.md` §2.2, §3 | walking is the Rust motor; Unreal sends intents only; the `TG_PostPhysics` hook no longer samples a CMC pose in the game |
| 3 | `WP-N5-fenced-grants.md` (N5b contract) | `UC_POSE` retired; the ring; incarnation keys; retention and `UC_RETIRED`, `UC_FULL` caps; the seat order |
| 3 | `WP-F1-entity-registry.md` §3, §6 | `UC_SEATING`; the registrar's incarnation-keyed kinds (flight control included) that F9 uses |
| 3 | `WP-F4-flight-rules.md` §3 | the host reads `ShipFlight(ship, generation, 0)` for `UC_PILOT`; `pilot_floor` retired |
| 4 | `WP-P5-lifts.md`, `WP-P6-seats-ladders-boarding.md` | under the driver: lift buttons send `UC_LIFT_CALL` and the lift is presented from the rules; sensor doors from the rules; ladders auto-mount in the rules; seats claim and release on the use key and present descriptors |
| 4 | `WP-F0-phase1-plan.md` row F11 | the walk-out is the Golem's into the Lorville hangar, F8's route check |
| 4 | `WP-F0-phase1-plan.md` row F8 | the exit check as measured (§11 PR 4) and §13's answers |

## 16. Out of scope

- Walker–walker contact, on-foot combat, armed stances, prone, swimming, zero-g traversal and EVA, mantling and
  ledges, sliding, fall damage.
- Walking on terrain or a city, hangar → body walking, the hangar's ship and personnel elevators, hangar doors in the
  rules.
- Walkers and carriages shared between sessions (Phase 2's network); witnessing and server replay of walkers
  (Phase 3); cheat checks on `Place`.
- Ladder jump-off, slide and mid-ladder exit; lift bends; carriage grids.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f8-brief-terra1.md`) | 16 (11 P1, 5 P2) | Revised (r2). **1** the lift plan replaced by a discrete trapezoid with integer ramp and plateau ticks, `s(0) = 0`, `s(N) = L`, monotone, peak and acceleration bounds, C2 values and corner-case tests; legs are never interrupted (§6.3). **2** the Walking tick written step by step: `vel ← u + v_sup` always, the jump consumed by sequence in every case, no gravity on the takeoff tick, the witness tick by tick and a jump from a rising carriage (§4.3). **3** seats, doors and lifts keyed exactly by `(kind, ship, generation, ordinal)` (no hash, so no collisions), `UcGrantCommand`/`UcSeatSpec` v3.4, `retire_incarnation`, re-creation tests (§6.1). **4** no transition history: doors, lift holders and seats follow the registrar's latest state with history-free laws, lift legs are logged `UC_LIFT_GO` commands, walkers live only in their actor's session; skipped-read, delay, handoff and restore tests (§2.1, §6.1–6.4). **5** per-actor watermark retirement in id order, stopping at pending ids, one row per request, `UC_RETIRED` for holes, a stated retry guarantee, 384-row refusal, detach/reattach (§8.1). **6** fixed caps for actors, rows, leases, the seat catalog and the ring; incarnation reclamation; `bound_bytes` from caps; churn in the hour tests (§8.2–8.3, §11). **7** a walker-specific relocation: point velocity and support velocity carried, `angular` 0, facing re-projected, one checked increment for every frame change including `Place` and seats (§4.10, §5.2). **8** SeatPending until the incarnation, pose and relocation resolve, never bypassed; SeatHold for blocked exits (§6.4). **9** a 32-sample ring with `seq` and gaps, an observer reading it through delay channels, link history with velocity conversion at the older sample's tick, extrapolation and discontinuity rules; the F0 test through that path (§7.5–7.6). **10** every operand bounded (scales ≤ 1.0, speeds ≤ 100 m/s, ±2⁴⁰ saturation, lift and ladder operands), the dead-reckoning square < 2⁸⁸, sample velocity proved within `i32`, bound tests (§3.4, §10). **11** a BVH with linear memory replaces the grid; a refused carry stops the move; feature order, validity, ties and initial-overlap normals specified; an exact rational oracle with adversarial and N6 cases (§4.4–4.5). **12** extents kept in record order (crouch radius 0.37 m, wider than standing); both stance changes clearance-checked; a swept vertical adjustment with ceilings and overhangs (§3.1.2, §4.6–4.7). **13** the actor's stored `maxClimbAngle`; the ground step's order (probe, swept adjustment, support) and non-walkable, zero and tilted cases; multi-angle tests (§4.6, §4.8). **14** Unreal sends intents only: lift departures, ladder reach, lift path and seat-exit clearance are rules decisions; replay and presentation-independence tests (§6.1, §6.3–6.4, §11 PR 4). **15** a complete transition descriptor in `UcWalker`, with a sequence number, in every baseline (§6.6, §7.4). **16** door and lift state with their commands moved to PR 2 so its reachability test stands alone; PR 4 waits for F9's parts, with ownership of the keys stated; §12 gains a disposition column and §14 a test column covering every declared policy. Also renumbered after WP-F6 (kinds 7–8, commands 22–26, ABI v3.4, encoding 5, checkpoint v7, rules 5) |
| 2 | Terra (`out/review/f8-brief-terra2.md`) | 10 (4 P1, 6 P2) | Revised (r3). **1** no reconstruction is claimed: the latest registrar state applies when read; the guarantee is stated as replay exactness, a measured lag (p99 ≤ 1, max ≤ 6 ticks) and the listed consequences of a lag; tests compare a bound session with skipped and delayed reads against an unbound session fed the same system commands, and assert positions and modes (§6.1, §11). **2** flight control keyed by the pilot seat's incarnation (`ShipFlight`, kind 12), acquired, renewed, expired and released with it; the host's `UC_PILOT` read keyed; WP-F4's `pilot_floor` retired; re-creation tests with the pilot seat held (§6.1, §15). **3** transitions start only within `T_MAX` = 16 m per axis, seats resolve only within 4 m, ladder and seat offsets admitted ≤ 5 m; a per-tick bound table for every quantity the motor writes; boundary tests at `T_MAX` and `T_MAX + 1` (§3.4, §6.4, §6.6, §10.2). **4** the route walk-out is the Golem's (pilot seat → its own exit → the Lorville hangar), with a Golem reachability test and a PR 1 blocker report; the C2 stays for traversal automation (§5.3, §11). **5** overlap handled by a motion-independent overlap set: triangles intersected at a sweep's start are left out, so a walker is never stranded (it may pass through them, declared); tests with an intersecting axis and inside a door slab (§4.5). **6** support velocity is the support point's velocity carried into the walker's frame through the member's links, for every member; ground-stop riders on translating and yawing ships, exterior riders (§4.6). **7** the sample cursor is `(generation, seq u64)` with defined gap rules across re-creation, tested with a slow observer (§7.5–7.6). **8** `animationTravelDistance` in `[0.1, 100]` rungs and the metres per rung in `[10 µm, 2 m]`, the climb targets ≤ 100 m/s, zero and boundary tests; a divisor sweep lists every divisor's lower bound (§3.4, §10.2). **9** `bound_bytes` derived in code from the containers (B-tree node bound, reserved buffers, the channel) under tighter caps (1,024 actors, 128 rows each), and pinned by counting-allocator tests at the caps and through the hour test (§8.2–8.3). **10** the lift's queue, doors, gateway, departure and dwell, door sensors, ladder auto-mount and seat timing move into the rules; Unreal sends intents only (lift calls on the button press, use-key seat claims and releases); the independence test runs scripted tick-stamped intents through the live path at 60 and 30 fps, with presentation collision and checks disabled and clips slowed, comparing state hashes (§6.1–6.5, §9.3–9.4, §11 PR 4). Sweeps: every ship resource incarnation-keyed (published records carry the generation); velocities and support data stated in their frames; per-tick bounds tabled; divisors bounded; Unreal decisions removed (sensors, lift state machine, auto-mount, seat timing, fall recovery, spawn positions) |
