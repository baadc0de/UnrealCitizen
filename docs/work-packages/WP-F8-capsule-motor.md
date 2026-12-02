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
- **traversal** in the rules: doors (pack apertures and their sensors) and the C2's lift (its queue, doors and motion)
  as session commands, seats from the registrar's latest seat state, and ladders. Unreal sends intents only, and every
  timing and geometry decision that changes canonical state is the rules';
- **walking samples** with velocity, at a re-set rate, through a bounded per-actor ring in the registrar, and the
  registrar's retention bounded with fixed caps;
- all of it for **one session** (Phase 1 is single-player): what only multi-session play needs is named in §16.
- **Unreal**: first person presents the canonical walker; CharacterMovement no longer moves the player in the game.

**Acceptance (F0, row F8).** "Lift, ladder, door and seat automation green; ship → hangar frame switch with zero
stale-epoch applications; observer within 50 mm; registrar memory bounded over an hour." §11 turns each into a
measured check, run through the paths the game uses.

**Dependencies.**
- **F1** (merged).
- **F6's numbering** (WP-F6 at `61a0855`, §8, §13). F6 lands first and takes pack section kind 6, world schema 3,
  command 21, event codes 64–71, ABI v3.3 (`UC_CAP_QUANTUM` = 32,768, `UcBuffers` and `UcPublication` 136 bytes),
  registry encoding 4, checkpoint v6, `RULES_VERSION` 4 and `UC_EVENTS_PER_TICK_MAX` = 196,992. F8 takes the next free
  numbers: kinds **7** (`actor`) and **8** (`interior`), commands **22–25**, no events (codes from 72 stay free), **ABI
  v3.4** (`UC_CAP_WALK` = 65,536, `UC_CAP_WALK_GRANTS` = 131,072), registry encoding **5**, checkpoint **v7**
  (`UCN1CP07`), `RULES_VERSION` **5**; F6's event bound stays as it is (§6.1). F8 reads no world section field of its
  own, so world schema 3 changes nothing here. If F6's numbers change before it merges, F8 takes the next free ones.
- **F9** for PR 3's registrar integration (incarnation-keyed seat and flight-control resources, WP-F1 §6) and for PR 4
  (the scenario bundle in the game's session and placed ships with their identity) (§9.1).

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

Each PR builds, has its own exit, advertises only what it completes (§7) and does not need a later PR's code. Unbound
sessions (corpus, offline) accept every command of §7 from their caller.

1. **PR 1 — data.** Section kinds 7 `actor` and 8 `interior` (§3): the player's stances, speeds, inertia, slopes and
   jump; a ship's grid gravity, door timings, sensors, lifts (with their doors, gateways and carriage box), ladders
   (every field the runtime reads, the dismount variants) and seat exits; an environment's grid. Writers, prep,
   `scenario-verify`, requirements, the archive test. Exit: §11 PR 1.
2. **PR 2 — the motor and the ship states** (`UC_CAP_WALK`). The walker kind, state, encoding and restore of Walking;
   input; the motion law; the broad and narrow phase; ground, steps, slopes, jump, stances; gravity in ship and
   environment frames; membership crossings; `Place`; doors (`UC_DOOR`), sensors and the lift's phase machine with its
   ground contact (`UC_LIFT_CALL`); reserved capacity; ABI v3.4 (the final `UcWalker` layout); the prepared start
   (`scenario-start`, which needs this PR's probe); the corpus; determinism; cost; reachability on the real C2 and the
   Golem (§2, §4, §5, §6.2, §6.3, §7.1–7.4, §9.2's data path). Exit: §11 PR 2.
3. **PR 3 — traversal and the registrar** (`UC_CAP_WALK_GRANTS`). Transitions; seats (`UC_SEATING`) and the pilot-seat
   demand rule; ladders; the remaining modes' restore; the host's latest-state reads and their corpus ingestion; walking
   samples and the ring; bounded retention and the byte metric; the Rust observer (§6.1, §6.4–6.6, §7.5–7.6, §8). Its
   registrar integration uses F9's incarnation-keyed seats (§9.1). Exit: §11 PR 3.
4. **PR 4 — Unreal.** The walker driver behind an SCBridge extension point, first-person presentation, lifts, ladders,
   seats and doors under the driver, the door access check, the grant subsystem, the automation, the Golem walk-out,
   the frame-switch, observer, replay, independence and one-hour runs, and `viewer/verification/WP-F8.md` (§9, §11).
   Exit: F0's check, §11 PR 4.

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

### 2.1 Kind, identity and the single-session scope

- **`Kind::Walker` = 3** (ship 1, body 2). A walker's `content` is the ordinal of its `actor` section among the
  bundle's actor sections (zero-based).
- A walker's persistent id is its actor's id (`UcConfig.actor` in a bound session): one walker per actor.
- **Phase 1 is single-session** (WP-F0: every F8 exit check runs in one session). A walker, the ships it walks in, their
  doors and lifts live in **one** session; no other session holds or drives them. What only multi-session play needs is
  out of F8 and named in §16 (finding r4-5): shared ship incarnations, door and lift sharing between clients,
  cross-session sample streams, concurrent registrar callers. The registrar keeps what Phase 1 needs from it: seat and
  pilot grants (WP-N5, WP-F4), Garage and pads, and the bounded walking-sample ring.
- Body entities keep F1's point behaviour. A walker is not a test-seat holder.

### 2.2 The walker part, and its encoding

Present exactly when `kind` is `Walker`. The entity's own fields: `frame`, `membership`, `pos` (the **feet**: the point
on the capsule's axis at ground level, s-units), `vel` (v-units, frame-relative, the support's velocity included),
`orientation` (the yaw quaternion of `facing` about the frame's +Z, F8-3), `angular` (always zero, §5.2).

**Wire grammar** (finding r4-18; registry encoding 5, little-endian, in this order). Fixed fields first, then optional
parts, each behind a `u8` presence tag (0 absent, 1 present) whose value the mode fixes; restore refuses any other tag.

| Field | Type | Meaning and rule |
|---|---|---|
| `mode` | `u32` | 0 Walking, 1 Ladder, 2 Transition, 3 Seated, 4 SeatPending, 5 SeatHold |
| `stance` | `u32` | 0 Stand, 1 Crouch; **0 in every mode but Walking** (a transition ends in Stand; Ladder and Seated use their own stance rows, §3.1, chosen by the mode) |
| `facing` | `u32` | yaw in µdeg, `[0, 360,000,000)`, from the frame's +X toward +Y |
| `grounded` | `u32` | 0 or 1; 1 only in Walking |
| `pose_epoch` | `u64` | the registrar's pose epoch for this actor (§6.4); 1 at creation |
| `jump_seq` | `u32` | the last consumed jump sequence |
| `discontinuity` | `u64` | incremented by `Place`; checked: at `u64::MAX` a `Place` is `DENIED` |
| `transition_seq` | `u64` | incremented by every transition started; checked: at `u64::MAX` no transition starts (the walker stays as it is) |
| support | tag, then `owner u64`, `generation u32`, `object u32`, `triangle u32`, `support_vel [i64; 3]` | present exactly when `grounded = 1` |
| input | tag, then the latched `UC_WALK` fields (§7.2), its `frame u32`, `membership u64`, `pose_epoch u64`, `expires u64` | present while latched; **cleared** at the start of stage 1 of the tick `k ≥ expires` and on a pose-epoch change |
| ladder | tag, then `ladder u32`, `h i64`, `rate i64` | present exactly in Ladder mode |
| remount | tag, then `ladder u32`, `until u64` | present while a remount delay runs; cleared at stage 1 of `until`; `until` computed checked (an overflow skips the delay) |
| transition | tag, then the descriptor (§6.6) | present exactly in Transition mode |
| seat | tag, then `ship u64`, `generation u32`, `pose u32` | present exactly in SeatPending, Seated, SeatHold, and Transition of kind seat-enter or seat-exit |

### 2.3 Frames and the commands a walker accepts

A walker lives in one frame: a ship frame (aboard), a content frame, or the root. Frames carry their children with no
inertial terms (WP-F4 §2, WP-F5 §2.3). A walker changes frame only through the **walker relocation** of §5.2, used by
membership crossings, seats and `Place`; F5's body crossings also use it for walkers.

**Commands by mode** (findings r3-7, r4-14). At execution, a command naming a walker is checked against this table;
otherwise it is `DENIED` with result 0 (F1's plain outcome; F8 adds no tagged results):

| Command | Walking | Ladder | Transition | Seated, SeatPending, SeatHold |
|---|---|---|---|---|
| `UC_WALK` input (latched) | yes | yes | latched, unused | latched, unused |
| `UC_WALK` `MountLadder` | yes | `DENIED` | `DENIED` | `DENIED` |
| `UC_WALK` `Place` | yes | yes (leaves the ladder) | `DENIED` | `DENIED` (the registrar holds a seat) |
| `UC_SEATING` (system) | yes | yes | yes | yes |
| `UC_DESTROY` | yes | yes | yes | yes |
| `UC_THRUST`, `UC_REFRAME` | `DENIED` | `DENIED` | `DENIED` | `DENIED` |

`UC_CLAIM` and `UC_RELEASE` (F1's test seat) keep their admission rule: a bound session refuses them at admission
(`trusted_ok`, `UC_BAD_COMMAND`) whatever their subject; in an unbound session one naming a walker executes and is
`DENIED` with result 0. Tests (§11 PR 2): every cell, admission in both session kinds, lane recovery of the receipt and
restore after it.

### 2.4 Encoding, capacity and restore

- **Registry encoding version 5**, checkpoint **v7** (`UCN1CP07`), `RULES_VERSION` 5. A walker row is the common entity
  fields, then §2.2's grammar. A ship row gains, after F6's quantum state, its aperture states (§6.2) and lift states
  (§6.3), **sparse**: a `u32` count and the entries differing from their initial state, in ordinal order, each in the
  order §6.2 and §6.3 list their fields.
- **Reserved capacity** (finding r3-14). `Create` of a ship is `DENIED` when the live ships' apertures would exceed
  **65,536** or their lifts **4,096** in total; every autonomous change then has its row. Checkpoint and publication
  maxima follow from the reserve.
- The golden encoding test gains a walker in each mode with every optional part, at the last usable values of
  `discontinuity`, `transition_seq` and a remount `until`, and a ship with a deferred door and a lift in Closing,
  written from this specification. `UC_CHECKPOINT_MAX_BYTES` is re-derived and published.
- **Restore** (offline only: `uc_restore` refuses a bound session, `ucsim/src/lib.rs:709`) validates every field and
  tag against the mode, the ranges of §7.2, `K < expires ≤ K + 60`, a ladder that exists with `h` in its clamp and
  `|rate|` within the ladder's admitted maximum, `remount.until > K`, a descriptor with `start ≤ K < start + duration`
  and `seq = transition_seq`, a seat whose incarnation is live with that pose (SeatPending excepted), and §6.2's and
  §6.3's per-state rules. Malformed-checkpoint tests change each field and tag by one unit.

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
| `airControl`, `airResistance` | same; `sub_145b7d3b0` | 0, 0 | ppm; **admitted only at 0** (the airborne law has no air control or drag; another value is refused until a package implements it) |
| `maxClimbAngle`, `minFallAngle`, `minSlideAngle` | same; `sub_145b7d3b0` | 50°, 50°, 75° | µdeg |
| `Mass`, `maxVelGround`, `timeImpulseRecover`; per stance `groundContactEps` | same (`maxVelGround` is not passed on by `sub_145b7d3b0`) | 110 kg, 32 m/s, 1 s; 0.01 m | carried, validated (finite, ≥ 0), unused (§14) |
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

### 3.2 `interior` (kind 8): a ship's or an environment's walkable interior

Section id: the vehicle's (beside its `vehicle`, `flight` and `quantum` sections) or the environment's (beside its
`environment` section); one for every vehicle and every environment the writer packs (empty lists where there are
none). Object, aperture and pose references are ordinals into the same id's contact section, checked at decode.

| Part | Fields | Source |
|---|---|---|
| grid (vehicle) | gravity (µm/s², pack basis), `inherit` flag | `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`; read by the client's grid code, `sub_142785270`, `sub_142987550`). C2 (0, 0, −9.81) m/s², not inheriting |
| grid (environment; finding r3-3) | gravity, `inherit`, extent (`WholeFrame` or a box), with provenance; **a sphere extent, which the shared extractor can return, is refused** for an environment (spherical grids are bodies', WP-F5) | the environment container's own physics grid, read by the same extractor F3's world pack uses for a kept frame's grid (`scviewer-core` `world_pack`). The `c2_hangar` hangar (`hangar_xltop_001`) and both route hangars: −9.81 m/s² along their −Z, `WholeFrame`, not inheriting (the route hangars' values equal their world frames', WP-F5 §1). An environment without a grid: absent |
| apertures | per aperture of the contact section: `open_ticks`, `close_ticks` | the decomposed package's clip that bakes that aperture's endpoints: its key count at its frame rate ÷ `SCItemDoorParams.DoorAnimationSpeed` (instance override, else class), in ticks rounded up (F8-1); 0 without a clip |
| lifts (vehicle) | per entity whose class has `SCItemElevatorParams`: entity id; `MaxSpeed`, `EasingDistance`, `OpenWaitTime` (ticks, rounded up); the carriage's objects (whose source placement is the carriage or one of its riders, by `parent_entity_id`) and their integer AABB at the rest stop; the carriage's gate apertures; the stops in chain order (positions, pack basis) with each stop's landing-door apertures; the gateway apertures with the stops whose legs pass them and the stops at which `Arrived at <n>` closes them; the rest stop | WP-P5 §4's `interiors[].lifts[]` and `interaction_links[]`. C2 `CRUS_Hercules_Lift_Platform` (`ea08b529-…`): 3.5 m/s, 5.1 m, 4 s; three stops at container z −14.65, −7.875 (rest), −0.5; gate, two landing doors, the belly hatch as gateway for legs to and from the ground stop, closed on arrival at 1 and 2 |
| door sensors (vehicle) | per proximity sensor bound to an aperture: its box (centre and half extents, µm, pack basis), the apertures it opens, its exit delay (ticks, rounded up) | the sensor entity's volume and `exitDelay` as DOORS-1 exports them (C2 `Door_Ship_Sensor_Proximity_1x1x1`: 1 m box, 0.5 s) (Read) |
| ladders (vehicle) | per ladder placement (finding r3-11): entity id; transform (origin at the bottom, axis up, facing); `height`; `autoMountable`; per end: `radiusWhenWalking`, `radiusWhenRunning`, `radiusOffset` (the approach point's offset from the ladder, distinct from `playerHorizontalOffset`), `approachAngle`, `facingAngle` (each **≤ 0 disables its test**, as the runtime's `Faces`), `remountDelay` (ticks, rounded up); `playerHorizontalOffset`, `mountClimbDistanceFromBottom`, `stopClimbDistanceFromBottom`, `stopClimbDistanceFromTop{Back,Left,Right}`, the top exits (back, left, right); `movementSpeedUpwards`, `movementSpeedDownwards`, `movementSprintUpSpeedScale`, `movementSprintDownSpeedScale`, `movementAcceleration`, `movementInertiaDecayRate` (rungs per second, per second², ratios); `userIgnoreStaticCollisions`; `animationTravelDistance` (rungs); the **climb loop's root rise over its whole length** (µm; the loop plays at speed 0 and is sampled by height, so it has no duration); per directed clip — `mount_bottom`, `mount_top`, `dismount_bottom`, and the six top dismounts `dismount_{back,left,right}_{left,right}` (exit direction × foot): its root displacement **and rotation** relative to the character root at its start (µm and quaternion, ladder basis) and its duration (`⌈clip length ÷ action speed × 60⌉` ticks, action speed > 0) | the placement's `ladder.definition` and `ladder.motion` as `SCLadderRecords.cpp` reads them (Read); the clips as `SCLadderRuntime.cpp` selects them (Read). C2 (WP-P6 §3): 7.25 m, right exit only, `approachAngleAtTop` 0; the right dismounts rise 2.10 and 2.13 m and move 1.06 and 1.65 m sideways |
| seats (vehicle) | per `Seat` pose: its id (the seat's port), the enter clip's duration, the exit sequence's duration (Deselect, Deploy and the exit clip), the exit end (the seat attachment composed with the exit clip's root displacement: µm and quaternion, pack basis) | the seat access records and clips as `SCSeatRuntime` selects them (WP-P6) (Read) |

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
    (≤ 60/s); angles in `[0, 90°]`;
  - stance radius in `[10,000, 500,000]` µm (at least 10 mm, so the touching class of §4.5 has a positive distance),
    half-segment in `(0, 500,000]` µm, `hc > r + h`, leg gap `≤ 2,000,000` µm, `capsuleAxis` exactly
    (0, 0, 10⁶) ppm for Stand, Crouch and Ladder; `jumpHeight ≤ 2,000,000` µm; spread sizes in `(0, 2,000,000]` µm;
  - grid gravity ≤ 2³⁰ µm/s² per component (F5's bound);
  - per vehicle: ≤ 1,024 apertures (the C2 has 46), `open_ticks`, `close_ticks` ≤ 2¹⁶ (the writer refuses a
    `DoorAnimationSpeed` or clip frame rate ≤ 0); ≤ 64 lifts, each 2 to 64 stops strictly monotone along exactly one
    pack axis (no bends, Declared), `MaxSpeed` in `[1, 10⁸]` µm/s, `EasingDistance` in `[1, 10⁹]` µm, `OpenWaitTime`
    ≤ 2¹⁶ ticks, every leg's plan `N ≤ 2²⁰` ticks (§6.3, checked for every stop pair), carriage objects valid and
    disjoint between lifts; ≤ 256 sensors, half extents in `[1, 10⁸]` µm, exit delay ≤ 2¹⁶ ticks;
  - ladders (≤ 64 per vehicle): height in `[1, 10⁸]` µm; `animationTravelDistance` in `[10⁵, 10⁸]` ppm (0.1 to 100
    rungs); the climb loop's root rise in `[10³, 10⁷]` µm, and the metres per rung `ρ = rise ÷ travel` at most
    `2 · 10⁶` µm (so `ρ ∈ [10, 2 · 10⁶]` µm); speeds in `(0, 10⁸]` ppm of rungs/s, `movementAcceleration` and
    `movementInertiaDecayRate` in `(0, 10⁸]` ppm of rungs/s², sprint scales in `[0, 2 · 10⁶]` ppm; the resulting climb
    targets ≤ 10⁸ µm/s (F8-14); `playerHorizontalOffset`, the radii, `radiusOffset` and every clip root displacement
    ≤ 5 · 10⁶ µm; remount delays ≤ 2¹⁶ ticks; played clip durations 1 to 2¹⁶;
    **a nonempty climb interval** `stopClimbDistanceFromBottom < height − max(stopClimbDistanceFromTop over the allowed
    exits)` (at least one top exit allowed), **legal mount heights**: `mountClimbDistanceFromBottom` and
    `height + mount_top`'s root rise both inside that interval;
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
  `Player` (the five selected GUIDs included); the C2's grid, lift (stops, gate, landing doors, gateway, `OpenWaitTime`,
  carriage AABB), sensors, ladder (7.25 m, `autoMountable`, both ends' radii, `radiusOffset`, `approachAngleAtTop` 0
  disabling the test, remount delays, right-only top exit, the climb loop's whole-length rise of 1.00 m with no
  duration, the six top dismount clips with the right exit's two foot variants' displacements) and seats; the
  environment grids of `c2_hangar`'s hangar and both route hangars (equal to the route's world frames); the Golem's
  and Gladius's interiors; each against `scviewer record` read independently; every aperture duration against its
  package clip.
- The prepared start is PR 2's (§9.2), since it grounds the pose with PR 2's probe (finding r4-16).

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
4. **Skipping a ship** (finding r3-5). Each vehicle asset has a **contact reach** `ρ_c`, computed once at session
   creation: the exact ceiling of the largest distance from its pivot to any vertex of its `Deck` and `Hull` triangles,
   **both** aperture endpoints included, and of every carriage's objects at **every** offset of its admitted travel
   (the carriage AABB swept over its axis range from the lowest to the highest stop, the ground-contact shortening
   included since it only shortens). With `B = ρ_c + hc + h + r + |d|₁` (s-units, `< 2⁵⁴` by admission: pack points
   within ±2³¹ mm, `|d| ≤ 2⁴¹`), a ship is skipped when **any axis** of the exact `i128` difference between the capsule
   start and its pivot (carried into one frame) exceeds `B` — tested per axis **before** any squaring, so positions
   anywhere in F4's range never overflow (finding r4-7). Only a ship within `B` on every axis reaches the rebasing of
   §4.5, whose millimetre offsets are then below 2³³. `HullBox::reach` is not used for walkers. The same per-axis
   rejection precedes every squared distance in F8 (grid membership, ladder radii, seat reach, sensor and lift-path
   boxes).

Members are ordered 1, 2, then ships by persistent id. Another frame's geometry is queried in its own coordinates: the
sweep's start and displacement are carried down or up the links (F8-7), the capsule axis carried as a direction, the
hit normal rotated back. **A carry a link refuses refuses the walker's whole move for the tick** (position and velocity
unchanged, counted in `UcStatus`; Declared): the walker never moves through geometry it could not test.

### 4.5 Sweeps

**Broad phase** (`uc-rules/src/broad.rs`, shared with F7; whichever lands first owns it). Static bounding-volume
hierarchies built once at session creation, outcome-neutral (finding r3-5):
- **per contact section**, one tree over its `Deck` and `Hull` triangles that are neither carriage objects nor
  aperture-bound, plus every aperture-bound triangle of **both** endpoints (closed and open), each tagged with its
  aperture and endpoint; a query filters the tagged triangles by the aperture's collision at tick `k` (§6.2);
- **per carriage**, one tree over its objects (gate apertures' both endpoints tagged likewise) at the rest stop; a query
  is translated by minus the carriage's displacement (exact, one pack axis) and its hits translated back;
- `Grid` triangles have their own tree;
- nodes hold integer AABBs; a node with more than 8 triangles splits at the median of its triangles ordered by the
  integer centroid (the vertex sum) along the node's longest axis (ties to the lower axis), then by `(object,
  triangle)`; memory is at most `2n` nodes of 32 bytes plus `n` indices (`n ≤ 2²⁰`, §3.4); depth ≤ 64;
- a query returns every eligible triangle whose AABB meets the query AABB, in `(object, triangle)` order.
**Tests**: every query of the trees against a brute-force scan; and the **complete contact query** (members, skips,
trees, filters, carriage transforms) against a brute-force query over every triangle of every member, for walkers on
the C2's open rear ramp beyond its hull box, beside a door in each state, on and under the carriage at the displaced
ground stop, and on random and adversarial sections (one huge triangle, degenerate, coincident).

**Narrow phase** (`contact::capsule_cast`, new). A capsule (segment `c ± u h`, unit axis `u`, radius `r`) translating
by `d` meets a non-degenerate triangle at the earliest `t ∈ [0, 1]` with `dist(segment(t), triangle) ≤ r`: the ray
`c + t d` against `M = triangle ⊕ segment ⊕ ball(r)`. Let `n̂` be the triangle's unit normal and `ε = 10⁻¹²`. `M` is
covered by these features, each tested **on both of its sides**, in this fixed order:
1. **Planar features** (finding r3-4). If `|u · n̂| > ε`: the two triangle copies at `± u h`, each offset by `+r n̂` and
   by `−r n̂` (four planes), valid inside the closed copy (barycentric coordinates ≥ 0, binary64). If `|u · n̂| ≤ ε`
   (the axis lies in the plane, as for an upright capsule and a vertical wall): `triangle ⊕ segment` is a planar convex
   hexagon `H = conv{vᵢ ± u h}`, tested as the two planes `H ± r n̂`, valid inside `H` (its convex hull computed in the
   plane's 2D coordinates, point-in-convex-polygon in binary64).
2. The three parallelograms `edge ⊕ [−u h, u h]` (skipped when the edge is parallel to `u`), each offset by `±r` along
   its normal, valid inside the closed parallelogram.
3. The six edge copies (`edge ± u h`) and three vertex segments (`vertex ⊕ [−u h, u h]`) as finite cylinders of radius
   `r`, valid when the hit's axial parameter lies in `[0, 1]`.
4. The six vertex copies (`vertex ± u h`) as spheres of radius `r`.
**Cylinders and spheres by closest approach** (finding r4-9), never by a quadratic's discriminant: with `w` the ray
origin relative to the axis line (or the centre) and `e` the ray direction, both with the axis component removed for a
cylinder, the closest-approach parameter `t_c = −(w · e) ÷ (e · e)` and the squared minimum distance `m² = |w + t_c e|²`
are computed directly. If `m` lies within `10⁻⁶` mm of `r` (the **uncertain band**), the decision hit-or-miss is taken
**exactly**: the squared distance from the integer-derived ray line to the integer axis (or centre) is a rational in
the s-unit and millimetre integers, compared with `r²` in 256-bit integer arithmetic. Outside the band the binary64
comparison decides. A hit's parameter is `t_c − √((r² − m²) ÷ (e · e))` (`libm::sqrt`, the radicand clamped at 0); a
root outside `[0, 1]` is no hit. The earliest valid `t` wins;
equal `t` within a triangle keep the earlier feature; across triangles and members, the earlier `(member, object,
triangle)`. The normal is the feature's (the plane's offset direction, or the unit radial direction from the cylinder
axis or sphere centre to the hit), in ppm (F8-8). Degenerate triangles (zero integer normal) are dropped at load.

**Contact at the start** (Declared; findings r2-5 and r3-12). At a sweep's start each triangle within `r + 10⁻⁹` mm of
the segment (exact segment–triangle distance in binary64) is classed by that distance `δ`:
- **penetrated**, `δ < r − 0.5 mm` (deeper than half the skin): it joins the **overlap set** and is left out of the
  sweep, whatever the motion, so a walker inside a closed door's slab, under a carriage that moved onto it, or placed
  into geometry can always leave (and can pass through what it penetrates, §14);
- **touching**, `r − 0.5 mm ≤ δ ≤ r + 10⁻⁹`: its normal is the unit vector from the triangle's closest point to the
  segment's (well defined, since `δ ≥ r − 0.5 mm > 0` by the admitted `r ≥ 10 mm`), independent of the motion; it blocks
  (a hit at `t = 0`) exactly when `d · n < 0`.
Both classes depend only on the start pose. A walker with a penetrated triangle is counted (`walk_overlaps`).

**Coordinates.** Each query rebases on the start's floor millimetre in the member's frame: points `p − o` exact in
`i64` then `f64` (`|p − o| < 2³³`), the start remainder `rem ÷ 3,600,000` and `d ÷ 3,600,000` (one IEEE division
each). Only `t` and the normal leave a query.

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

**The oracle.** An independent implementation in exact rational arithmetic (the 256-bit integers F5's oracles use, or
`num-bigint` rationals in the test crate). Along the path the segment–triangle distance is convex in `t`, so it first
**brackets the minimum** (bisection on the sign of the distance's derivative, as `contact::capsule` does,
`contact.rs:93`); if the minimum exceeds `r` there is no hit; otherwise it bisects the entry on `[0, t_min]` to 2⁻⁴⁰.
`capsule_cast` must agree with the oracle on every hit-or-miss decision (no grazing exception) and on `t` within
`2⁻³⁰ + 10⁻⁶ mm ÷ |d|`, normals within 10⁻⁶. Cases: 10⁵ random (arbitrary unit axes), and adversarial: **a wall-interior
hit** (an upright capsule moving normally into the middle of a large vertical triangle, both sweep endpoints clear of
it, the end on the far side); **the long grazing pass** (a 10 mm capsule passing a vertical edge at `10 mm + 1 s-unit`,
starting 300,000 mm away and travelling 305,000 mm: a miss) and its matching hit at `10 mm − 1 s-unit`; grazing at
distance `r` exactly and `r ± 10⁻⁶` mm; motion parallel to a face, an edge and
an axis; `u` parallel to the face and to each edge; zero-area triangles; starts in each contact class at every
feature; points at ±2³¹ mm from the rebase origin; every N6 capsule query of the contact gate.

### 4.6 Ground, steps and slopes

**Walkable triangles.** A triangle is walkable for an actor when its face normal, oriented to the walker frame's +Z,
makes at most the actor's `maxClimbAngle` (the stored value, never a constant) with +Z: `n_z ≥ cos(maxClimbAngle) ·
|n|` in binary64 (F8-2). A table per (actor, contact section) is built at session creation for the section's own
frame; a member seen through a rotated link is tested at query time with the carried +Z. `minFallAngle` and
`minSlideAngle` are carried and unused (Declared).

**The ground step** (step 4 of §4.3; finding r3-12), with `f₀` the feet at the tick's start and `f₁` after collide and
slide:
1. **Probe, once over the intended interval.** A sphere of radius `r_g = min(spread) ÷ 2` (125,000 µm for Stand,
   Declared reading) sweeps straight down the frame's −Z at `f₁`'s horizontal position, its lowest point from
   `top = max(f₀_z, f₁_z) + g` down to `bottom = f₁_z − g` when `g₀ = 1` (stairs down), or to `bottom = f₁_z` when
   airborne (the tick's fall is already between `f₀_z` and `f₁_z`). Its span is `top − bottom ≤ 2g + |f₁_z − f₀_z|`
   (F8-11). Hits at `t = 0` are ignored.
2. **The contact and its walkability, independent of triangle order** (finding r4-2). The first hit's **contact point**
   `c` is the point of the triangle the sphere touches (the closest point of the triangle to the sphere's centre at the
   hit). All triangles hit at that same `t` (within `10⁻⁹` of `t`) and containing `c` (within 1 µm) form the contact
   group — a face, or the triangles sharing an edge or vertex. The contact is **walkable** when any triangle of the group
   is walkable; the recorded support is the group's lowest `(object, triangle)` walkable triangle. A non-walkable group
   gives no candidate.
3. **The step limit on the actual contact** (finding r4-2). The target feet height is the contact point's height,
   `z* = c_z` (F8-11), not the sphere's lowest point. When grounded at the start, the rise `z* − f₀_z` must be at most
   the leg gap `g`; a higher contact gives no candidate. So a 591 mm tread is refused at its edge as on its face, from
   any approach offset (the 590,000 / 590,001 µm boundary of §11 holds whichever triangle comes first).
4. **Vertical adjustment and commit.** With a candidate, the capsule sweeps from `f₁` to `(f₁_xy, z*)` along ±Z (§4.5's
   cast):
   - unobstructed: the feet reach `z*`; `grounded ← 1`, the support recorded, `vel_z ←` the support's;
   - obstructed going **up** (a ceiling or overhang above the step): **the step is not committed**: when `g₀ = 1`, the
     tick's horizontal move is undone (the feet return to `f₀`, the horizontal velocity relative to the support is set
     to zero) and **the ground step is run again at `f₀`** with the grounded interval, which re-validates the support
     there (finding r4-15: a support that moved or was destroyed during the tick is not kept); when airborne, the feet
     stay at `f₁`, `grounded ← 0`;
   - obstructed going **down**: by a walkable group, that group is the support at the committed feet; otherwise the
     feet stop there, `grounded ← 0`.
5. **No candidate**: `grounded ← 0`, support cleared; the walker falls from the next tick.
So a support is recorded only at the committed feet. The walker steps up onto a walkable top within the leg gap
(Stand 590 mm, Crouch 350 mm) when its capsule fits above it, and steps down within it. A narrow ledge supports the
walker when the probe sphere finds it (a 0.25 m foot, Declared). On a walkable slope the horizontal move and the probe
keep the feet on it (the data's `groundSlopeSpeedScale` is 0); on a non-walkable one there is no support and an
airborne walker slides down.

**Support velocity**, always in the walker's frame. The support's **local velocity** is the carriage's velocity this
tick for a carriage triangle (§6.3, in its ship's frame) and zero otherwise. `support_vel` is the point velocity of the
probe's hit point in the walker's frame: the local velocity carried through the member's links with the hit point as
`r` (`v_s + R v + Ω × R r` per link, F4's link algebra, F8-7). For member 1 of a content frame it is zero; for member 1
of a ship frame it is the local velocity; for a ship seen from its parent (members 2 and 3) it includes the ship's
translation and `Ω × r`. A rider that relocates to the hangar at the ground stop carries its velocity (the carriage's
plus the ship's point velocity) through the relocation; the next probe in the hangar frame re-derives its support
velocity the same way; a walker on a moving ship's exterior is carried. A carry the link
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

`UC_WALK`'s action `Place` (§7.2), allowed in Walking and Ladder modes only (§2.3: `DENIED` while the registrar holds
a seat, in a transition, or seat-pending). The target frame must be the walker's frame, its parent, or a ship frame
whose parent is one of those, the position admitted, the facing given. It is a **walker relocation** (§5.2) to the
target pose, not a carry: membership `+1` (checked; exhausted → `DENIED`), `vel ← 0`, `grounded ← 0`, Walking, Stand,
`discontinuity += 1`, support and ladder cleared, `remount` cleared. Any later command naming the old
`(frame, membership)` is `STALE`. It serves automation teleports and respawns; the scenario start is a `Create` at the
prepared start pose (§9.2).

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
- **Velocity**: the feet's point velocity carried (`v' = v_s + R v + Ω × R r`, F4's link algebra).
- **Facing**: the carried forward vector's frame-XY direction, `atan2` to µdeg (F8-12); a near-vertical forward vector
  (`|xy| < 10⁻⁶` of its length) keeps the old facing. `orientation` re-derived. **`angular ← 0`**: the frame's `Ω` is
  not carried into a walker's spin (walkers have none, Declared).
- **Support**: **cleared**, `grounded ← 0` (finding r4-15). A support's walkability is relative to the frame's +Z, so
  it is never carried across a frame change; the next tick's ground step (airborne interval, one tick's fall) finds and
  validates the support in the new frame. A walker cannot jump on the tick after a relocation.
- **Membership**: `+1`, checked; with the carried velocity or support velocity beyond ±2⁴⁰, a position outside the
  admitted range, a refused link, the depth limit or an exhausted epoch, the relocation is refused and nothing
  changes (a crossing is retried next tick).
- A relocation increments membership once; a tick can relocate a walker several times only through F5's body
  crossings (WP-F5 §2.5, each one increment) followed by at most one ship crossing below.

**Crossings** (stage 6, Walking mode only, at most one ship crossing per tick, after F5's body crossings). Both tests
are made on **one capsule, the ship's capsule** (finding r3-13): the capsule upright **in the ship's frame** (axis the
ship's +Z) standing on the walker's feet carried into that frame. Its **axis segment** runs from `feet_S + hc − h` to
`feet_S + hc + h` along the ship's +Z.
- **Exit.** A walker in a ship frame `S`: its ship's capsule is its own capsule; if its axis segment is outside `S`'s
  `Grid` volume and farther than `r` from every `Grid` triangle, it relocates to `S`'s parent.
- **Entry.** Otherwise, for each ship `S` whose frame's parent is the walker's frame, in persistent-id order: the
  walker's feet carried down `S`'s link give `feet_S`; if the ship's capsule there touches or lies inside `S`'s
  `Grid` volume (`in_grid` with the ship's +Z), the walker relocates into `S`; the first such ship wins.
- **Hysteresis** (Declared): entry when the ship's capsule touches the grid, exit only when the same capsule is outside
  it by `r`. Both tests read the same feet point and the same axis, so the band is `r` (360 mm standing) whatever the
  ship's attitude, against a relocation error of micrometres (WP-F3 §6). On a rolled ship the walker's own capsule in
  the hangar frame differs from the ship's capsule, but it is never the one tested. Test: a stationary walker at a
  grid face of a ship rolled 90°, and at 45°, for 3,600 ticks: no relocation after the first.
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

### 6.1 Intents, and what the registrar still decides (PR 3)

**What Unreal sends: intents only**, a player's or script's decision at the moment it is made:
- `UC_WALK`: move, facing, gait, jump, crouch; `MountLadder` on the use key; `Place` (an automation teleport or a
  respawn, an explicit input);
- `UC_DOOR`: an order for a mapped ship door (the use key, Ship Link, or the cargo job's explicit close-and-lock at its
  end) (§6.2);
- `UC_LIFT_CALL`: a stop requested by a lift button or a floor panel (§6.3);
- registrar requests for **seats** (the use key: claim and release) and the grants that are not walking state (pads,
  Garage).
Every timing and geometry decision that changes canonical state is the rules': door sensors, an occupied doorway on a
close and every door clip's timing (§6.2), the lift's queue, doors, ground contact and departure (§6.3), seat entry and
exit timing and clearance (§6.4), ladder auto-mount, reach and dismount (§6.5). The game's checks (`StandingClear`,
`LiftPathObstacles`, `DoorInUse`, `DoorwayOccupied`, `IsDoorPlaying`, its door sensors, its lift state machine, its
post-grant door corrections) are presentation only, or are removed for mapped doors and lifts under the driver (§9.3).
Fall recovery is removed under the driver: a fallen walker stays where the rules put it.

**Door access** (amends `docs/04-persistent-universe.md` §3's boundary statement). Before sending `UC_DOOR` the game
applies Ship Link's access policy (`FSCShipDoorPolicy`) to facts that are not presentation observations: the actor's
role, the door's group and cargo flag, the canonical `locked` bit from `UcAperture`, and **inside or outside** as the
walker's frame in the latest publication (the ship's frame or not). The light-area use test and `DoorInUse` no longer
take part. An order made within a tick of a crossing may be judged on either side; once sent, its outcome is the
logged `UC_DOOR`.

**What the registrar still decides in Phase 1.** Seats (with the pilot's flight control, WP-F4) and the grants that are
not walking state. Mapped doors and lifts under the driver **no longer use the registrar** (finding r4-4): in one
session nothing else contends for them, so their orders are session commands. N5b's door and lift sharing between
clients is Phase 2's (§16). For seats, the rules take the registrar's **latest** state as system commands, as
`UC_PILOT` does:

| Resource | Latest state read | System command (bound sessions) |
|---|---|---|
| Ship flight control | holder, epoch | `UC_PILOT` (WP-F4 §3) |
| The actor's seat pose | seat (ship, generation, `Seat` pose ordinal) or walking, pose epoch | `UC_SEATING` |

- **Keys.** Seat and flight-control resources are keyed by the ship incarnation, as WP-F1 §6 assigns to **F9**
  ("Registrar fencing"); F8 consumes F9's keys and needs from F9's seat catalog the `Seat` pose ordinal and the pilot
  flag of each seat, and from the actor's pose the seat's ship incarnation and pose ordinal. F8 defines no registrar
  keys, catalogs or keyed calls of its own.
- The host of a bound session reads these in its `Registrar::advance(tick, read)` call every tick and, when an epoch
  differs from the last one submitted, submits **one** system command per entity for the next tick (the latest state,
  coalesced), with source sequence and request zero, no lane and no receipt. A busy registrar skips that tick's read
  (counted, `registrar_skips`). A system command applies only when its epoch is greater than the stored one.
- **Events** (finding r4-8). A system command emits the ordinary command event, as `UC_PILOT` does. At most one
  registrar system command per live entity per tick (`UC_PILOT` per ship, `UC_SEATING` per walker), and ships plus
  walkers are at most `limits::LIVE`, so WP-F6's term "registrar transitions: at most `limits::LIVE`" still holds and
  `UC_EVENTS_PER_TICK_MAX` = 196,992 is unchanged; F8's caller commands (`UC_WALK`, `UC_DOOR`, `UC_LIFT_CALL`) are inside
  the callers' 128. F8 amends WP-F6 §8.1's derivation text to name `UC_SEATING`. Test: a full caller queue with a pilot
  and a seating change for every live entity in one tick, near watermark exhaustion.
- **The guarantee, stated as it is** (Declared): the rules apply the registrar's latest seat and pilot state when the
  session reads it, and do not reconstruct missed states. (1) Replay of the session's log (system commands ingested
  through the system path, below) reproduces every outcome. (2) A skipped read delays the effect by one tick per skip;
  the count is reported. (3) A claim and release both decided between two reads leave the walker walking where it was,
  two pose epochs on. No lag metric across clocks is claimed (finding r4-6: removed with the cross-session scope).
- **Offline ingestion.** A corpus command of a system kind (`UC_PILOT`, `UC_SEATING`) with source sequence and request
  zero is injected through the host's system path at its logged tick and position, not admitted through the caller
  path (which refuses it, `host.rs:549`). `UcCorpusCommand` is unchanged.
- **Restore** is offline only (`uc_restore` refuses a bound session).

### 6.2 Apertures (doors) (PR 2)

- **State**, per ship incarnation and aperture, in this order: `locked u8`, `ordered u8` (the last `UC_DOOR` target),
  `demand u8` (the rules' sensor or lift demand), `sensor_until u64`, `effective u8`, `since u64`, `settled u8`,
  `deferred u8`. Initially the pack's `initial_open` as both `ordered` and `effective` (absent: closed), unlocked, no
  demand, `settled = 1` (finding r4-10: the authored endpoint is in force from tick 0), not deferred.
- **`UC_DOOR`** (24, §7.3): ship incarnation, aperture, action (open, close, lock, unlock, close-and-lock,
  open-and-unlock). Applied at
  stage 1: `ordered` and `locked` updated. The game's access check (§6.1) precedes it.
- **Effective target**: open when `ordered` is open, or when `demand` is open and the aperture is not `locked`; else
  closed. It is recomputed **at stage 1** (after commands) and at **stage 6** (after sensors).
- **A change of the effective target** at tick `k` sets `since ← k`, `settled ← 0`. **A change to closed is checked for
  occupancy at once** (finding r4-10): if any walker's capsule meets the aperture's closed triangles at that moment
  (stage 1: walkers at the previous tick's end; stage 6: at this tick's end), `deferred ← 1` and the collision stays
  open; the deferral is re-checked at every stage 6, and when clear, `deferred ← 0`, `since ← k`, and the closed
  collision applies from tick `k + 1`. No walker ever steps against a closed endpoint that was decided while it stood
  in the doorway.
- **Collision at tick `k`**: open triangles when `deferred`, or when `effective` is open and (`settled` or
  `k ≥ since + open_ticks`); closed otherwise. `settled ← 1` once `k ≥ since + max(open_ticks, close_ticks)`. So an
  opening door blocks until its clip ends, and a closing door blocks at once unless deferred (Declared).
- **Sensors**: at stage 6 a sensor is occupied when any walker's capsule AABB meets its box (exact integer, per-axis);
  its apertures' demand is open while occupied and until `sensor_until = last occupied tick + exit_delay`.
- **Lift-bound apertures** (gates, landing doors, gateways) take their demand from the lift (§6.3) and refuse
  `UC_DOOR` (`DENIED`).
- **Capacity**: every aperture of every live ship has its row reserved at `Create` (§2.4).
- Content-frame apertures (hangar doors) stay at their initial state (Declared). Ships' hull contact is unchanged.

### 6.3 Lifts (PR 2): the rules run the lift

The rules own the lift's queue, doors, ground contact, departure and motion, from data and intents, following WP-P5's
reading of the game's logic (Read). There is no lift grant under the driver (one session; finding r4-1): a call is the
session actor's command. WP-P5's working behaviour is kept: the cold first press at the hold opens the doors; the
ground stop rests on the first surface below it.

- **State**, per ship incarnation and lift, in this order: `phase u32` (0 Idle, 1 Closing, 2 Gateway, 3 Moving,
  4 Opening, 5 Dwell), `at u32`, `at_offset i64` (the carriage's offset from the rest stop along the axis, s-units),
  `dest u32` (the **committed destination**, valid from Closing to the end of Moving; finding r4-11), `to_offset i64`,
  `start u64`, `n u32` (the plan's `N`), `until u64`, `blocked u8`, `dir i8` (the last leg's direction), `queue
  [u8; 5]` (stop + 1, or 0). Initially Idle at the rest stop, its offset, nothing queued; its doors at their initial
  state.
- **`UC_LIFT_CALL`** (25, §7.3): ship incarnation, lift, stop. Applied (queued) when the stop exists and the queue has
  room or already holds it; otherwise `DENIED`. A bound session requires the session's actor (no other caller exists).
- **The phase machine**, run each tick after ships and bodies and before walkers (§4.1 step 4), in lift order. It
  **settles**: it repeats the steps below until a phase has `until > k`, is `blocked`, is Moving short of its end, or is
  Idle with an empty queue (at most 8 steps per lift per tick), so zero-duration doors and a zero dwell pass within the
  tick and no stored phase other than Moving or a blocked one has `until ≤ k`.
  1. **Idle**, queue non-empty: choose the queued stop nearest to `at` in the last direction, else the nearest (ties:
     lower index) (Read: WP-P5 §5 step 1); remove it. If it is `at`: **open** (below). Else `dest ← it`, Closing:
     the gate and `at`'s landing doors' lift demand closed, `until ← k + max(close_ticks)`.
  2. **Closing** at `until`: if the leg to `dest` passes gateway apertures, their demand open, Gateway with
     `until ← k + max(open_ticks)`; else the departure check.
  3. **Gateway** at `until`: the departure check.
  4. **Departure check** for `dest`: every gate and `at` landing door has closed collision, every gateway of the leg
     open collision, and no walker's capsule other than a rider grounded on the carriage meets the carriage's swept
     AABB over the leg (exact integer AABBs, per-axis first). Then the **ground contact**: for a downward leg the
     carriage's integer AABB is swept along the axis from `at_offset` toward `dest`'s offset against the ship's parent
     frame's geometry (Deck and Hull; not this ship's own; triangles the box already overlaps and hits not opposing the
     motion ignored; P5's rule) with `contact::box_cast`; the first hit sets `to_offset` to the contact less the 1 mm
     skin (F8-17), else `dest`'s own offset. Clear and `to_offset ≠ at_offset`: Moving, `start ← k`, the plan for
     `L = |to_offset − at_offset|`. Clear and `to_offset = at_offset` (**zero travel**, a contact within the skin):
     arrival at once (step 5). Blocked: stay, `blocked ← 1`, re-checked next tick.
  5. **Moving** at `start + n`, and zero travel: `at ← dest`, `at_offset ← to_offset`; close the gateways whose
     `Arrived at` link names `dest`; **open**.
  6. **Opening** at `until`: Dwell, `until ← k + OpenWaitTime`.
  7. **Dwell** at `until`: Idle. A call for `at` during Opening or Dwell is merged: Dwell restarts its `until`.
  **Open** (one operation for a current-stop call and an arrival; finding r4-1): the gate and `at`'s landing doors'
  demand open, Opening with `until ← k + max(open_ticks)`. A new call never changes `dest` once committed.
- **The leg plan** (Declared discrete form of WP-P5's Read trapezoid, `a = v² ÷ (2E)`), for `L ≥ 1`:
  `n_r = min(⌈120 E ÷ v⌉, ⌈√(2 E L) ÷ v⌉)`, `n_c = max(0, ⌈L ÷ (60 v)⌉ − n_r)`, `D = n_r + n_c`, `N = 2 n_r + n_c`
  (`≤ 2²⁰`, admission); the offset after `n` ticks `s(n) = ⌊L n² ÷ (2 n_r D)⌋` for `n ≤ n_r`, `⌊L (2n − n_r) ÷ (2D)⌋` for
  `n_r ≤ n ≤ n_r + n_c`, `L − ⌈L (N − n)² ÷ (2 n_r D)⌉` for `n ≥ n_r + n_c`, `L` for `n ≥ N` (F8-13); the carriage is at
  `at_offset ± s(n)`. `s(0) = 0`, `s(N) = L`, non-decreasing; per-tick displacement ≤ `⌈L ÷ D⌉ ≤ 60 v`. C2: hold →
  top **N = 298**; ground → top **N = 418**; hold → the `c2_hangar` pad's contact (5.966 m) **N = 268** (WP-P5 measured
  4.46 s).
- **Geometry.** The carriage's objects, authored at the rest stop, are translated by the carriage's offset (exact).
  Riders are carried by their support velocity (§4.6). The carriage never pushes a walker (the departure check keeps its
  path clear; one that walks in later is in the overlap set). Its own grid is not used (Declared). At the ground contact
  the rider leaves the C2's grid and relocates to the hangar frame; stepping off onto the pad drops it about 21 cm,
  within the leg gap.
- **Restore** checks: `phase` in 0–5; Closing and Gateway with `dest` set and (`until > K` or `blocked`); Moving with
  `start ≤ K < start + n` and `n` equal to the plan's recomputation; Opening and Dwell with `until > K`; Idle with
  `until = 0`; distinct queued stops; offsets within the admitted travel.

### 6.4 Seats (PR 3)

The registrar's seat grant installs the actor's pose (seat, epoch + 1); release and expiry install walking (epoch + 1).
The game requests the claim and the release on the player's use key, at once (intents); every timing after that is
the rules'.
- **`UC_SEATING`** (23, system): walker incarnation; the latest pose, seat `(ship, generation, pose)` or none;
  `pose_epoch`. Applied when the epoch advances: `pose_epoch` is taken in every case, and the target becomes that seat
  or walking.
- **Seat target.** Already Seated, SeatHold or entering that seat: nothing else changes. Otherwise **SeatPending** with
  the seat (a ladder or transition in progress ends at once; the walker stops, `vel ← 0`, held, no motor, gravity
  ignored). Each stage 1 while pending, the seat is **resolved** when the incarnation is live, the pose exists, the
  walker is in that ship's frame or a walker relocation into it succeeds, and the feet are within **4 m per axis** of
  the seat pose (Declared from the seats' 1.6 m access points, WP-P6). Resolved: a Transition (§6.6) to the seat pose
  over the enter clip, then Seated. Unresolved: it stays pending; nothing bypasses those checks. The game shows "Seat
  unavailable" and the player's next use key releases; the rules never release on their own.
- **Seated**: the feet at the seat pose's origin, its facing, no collision or motor; the ship carries the walker.
- **Walking target** (release or expiry) from Seated, a seat Transition or SeatHold: if the standing capsule at the
  exit end touches no triangle of the contact set, a Transition to the exit end over the exit sequence's ticks, then
  Walking, Stand, airborne; else **SeatHold** at the current pose, re-checked each stage 1. From SeatPending the walker
  resumes Walking where it stopped.
- **Pilot controls follow the seat, not only the grant** (finding r4-19; amends WP-F4 §3). At the start of stage 3, a
  ship's latched demand counts as zero unless, besides F4's conditions, the pilot holder's walker — the walker whose id
  is the holder, when the session has one — is **Seated** in a pilot seat of that ship incarnation. A holder whose
  walker is SeatPending, entering, exiting or in SeatHold flies nothing; a holder without a walker in the session (F4's
  corpus cases) keeps F4's rule. Tests: demand during unresolved SeatPending, during the enter transition, when Seated,
  and after a release with a demand already latched.

### 6.5 Ladders (PR 3)

Ladders follow the existing runtime's reading (`SCLadderRuntime.cpp`, `SCLadderRecords.cpp`, WP-P6 §3), with every
geometry and timing decision in the rules. Positions are in the ladder's basis: origin at the bottom on the ladder
line, `x` outward, `z` up.

- **Choosing a ladder and its end** (deterministic): among the ladders of the walker's ship (all for `MountLadder`,
  `autoMountable` ones for auto-mount) without a pending `remount`, the end is the **top** when the feet's ladder-`z`
  exceeds half the height, else the bottom. The **approach point** is the end's point offset by its `radiusOffset`
  along `x`. The ladder is eligible when the feet lie within the end's radius of the approach point (walk radius for
  gaits 0–2, run radius for 3–5; per-axis rejection, then the exact squared distance), and, with `A` the horizontal
  direction from the feet to the approach point: the facing within `facingAngle` of `A`, and, for an auto-mount, the
  live input's move direction within `approachAngle` of `A`; **an angle ≤ 0 disables its test**. The nearest eligible
  approach point wins, ties to the lower ordinal.
- **Who mounts**: the rules auto-mount an `autoMountable` eligible ladder at stage 3 when the walker is Walking,
  grounded, Stand and its live move is nonzero; `MountLadder {ladder, end}` mounts an eligible ladder, else `DENIED`.
- **Mount**: a Transition over the mount clip to `(playerHorizontalOffset, 0, h₀)`, facing the ladder
  (`h₀ = mountClimbDistanceFromBottom` at the bottom; `height` plus `mount_top`'s root rise at the top); then Ladder.
- **Climbing** (`SCLadderRuntime.cpp:313-335`, the sprint scales a Declared use): with `ρ` = the climb loop's root
  rise per `animationTravelDistance` rungs, the live input's forward sign selects the target `movementSpeedUpwards · ρ`,
  `movementSpeedDownwards · ρ` or 0, times the sprint scales at gait 5; the rate moves toward it by at most
  `movementAcceleration · ρ` per second (nonzero target) or `movementInertiaDecayRate · ρ` (zero target) (F8-14).
  With `userIgnoreStaticCollisions` false the climb is swept (§4.5) and stops at contact.
- **The runtime's order, adopted** (finding r4-12; `SCLadderRuntime.cpp:321-336`): each tick `h' = clamp(h + rate,
  stopClimbDistanceFromBottom, height)`; with an upward rate, the top dismount is tried **at `h'`**: for each top exit
  in the order back, left, right that is allowed and whose threshold holds (`h' ≥ height −
  stopClimbDistanceFromTop[exit]`), the foot variant is right when `h' mod cycle ≥ cycle ÷ 2` (exact integers), else
  left; the clip `dismount_{exit}_{foot}`'s root displacement and rotation are composed with the climbing pose at `h'`;
  the first end whose standing capsule is clear is taken. With a downward rate at `h' = stopClimbDistanceFromBottom`,
  the bottom dismount is tried likewise. If none is taken, `h ← min(h', max(h, height − max(stopClimbDistanceFromTop
  over the allowed exits)))` (the runtime's ceiling). A dismount is a Transition to the end, then Walking, Stand,
  airborne; `remount ← (ladder, k + D + remountDelay)` (checked).
- **Reachability of the variants.** Which foot variant an upward exit takes depends on where `h'` first passes the
  threshold, so on the climb's step per tick. On the unchanged C2 (7.25 m, threshold 5.25 m, a 1.00 m cycle, at most
  about 18 mm per tick even sprinting) `h' mod cycle` at the crossing is about 0.25–0.27 m, so **only the left-foot
  variant of the right exit is reachable** there; PR 3 tests that variant on the C2 and both compositions on admitted
  fixtures whose thresholds fall on either side of the half-cycle.
- Not modelled (Declared): jumping off, sliding, the mid-ladder exit; the runtime's Unreal re-placement of a blocked
  exit (`ResolveSpawn`) is replaced by trying the next exit, else staying.

### 6.6 Transitions (PR 3)

A Transition moves the feet in a straight line from `p0` to `p1` (both in the walker's frame) over `D ∈ [1, 2¹⁶]`
ticks: `p(n) = p0 + ⌊(p1 − p0) · n ÷ D⌋` per axis (F8-15), `vel = p(n) − p(n − 1)`; the facing turns along the shorter
arc in proportion; no collision, no crossing. At `n = D` the next mode starts. A transition starts only when
`|p1 − p0| ≤ T_MAX` = 16 m (57,600,000,000 s-units) per axis and `transition_seq < u64::MAX`; otherwise it does not
start (a seat stays SeatPending, a mount is `DENIED`, a dismount stays on the ladder). So every transition tick moves
the feet by at most `T_MAX < 2³⁶` s-units per axis and `vel ≤ T_MAX < 2⁴⁰` v-units.

**Descriptor** (in this order; canonical and published, §7.4): `kind u32` (1 seat enter, 2 seat exit, 3 ladder mount
bottom, 4 mount top, 5 dismount bottom, 6 dismount top), `ref u32` (seat pose or ladder ordinal), `variant u32` (a top
dismount: exit × 2 + foot; else 0), `start u64`, `duration u32`, `p0`, `p1` (`[i128; 3]` each, s-units), `facing0`,
`facing1` (`u32`), `next_mode u32`. Its sequence is the walker's `transition_seq`. Every publication carries it, so a late
consumer reconstructs the presentation from one baseline.

## 7. Commands, publication and samples (ABI v3.4)

Record versions stay 3; every new record and array follows F1's extension rule; no existing record, array or call
changes its layout or meaning for existing callers. F8 emits no new `UcEvent` codes (72 onward stay free) and no tagged
receipt results.

**Two capabilities, each advertised by the PR that completes it**:
- `UC_CAP_WALK` = 65,536, **PR 2**: the walker kind, `UC_WALK`, `UC_DOOR`, `UC_LIFT_CALL`, the sensors and the lift
  phase machine, `UcWalker` (its final layout, the seat and transition fields zero until PR 3), `UcLiftState`,
  `UcAperture`, `UcStatus`, `UcBuffers` and `UcPublication` v3.4.
- `UC_CAP_WALK_GRANTS` = 131,072, **PR 3**: `UC_SEATING`, transitions, seats and ladders, the pilot-seat demand rule,
  the sample ring and its call, retention, and the retirement of `UC_POSE` `Use` (refused only when this bit is set).

### 7.1 `UC_CREATE` for a walker (PR 2)

Kind 3 (`UC_KIND_WALKER`), content = actor ordinal, frame, the feet (mm), velocity (mm/s; each axis within ±2⁴⁰
v-units after conversion, else `DENIED`), orientation (a yaw quaternion, else `DENIED`). In a bound session the
requested id must be `UcConfig.actor` (`UC_BAD_COMMAND`). The walker starts Walking, Stand, `pose_epoch` 1, airborne.
`UC_CREATE` of a ship is `DENIED` when it would exceed the reserved aperture or lift totals (§2.4).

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
- Executed in log order: a fence or `pose_epoch` that does not match is `STALE`; an action the mode does not allow
  (§2.3) or that is refused (§4.10, §6.5) makes the command `DENIED` (result 0) with nothing latched; otherwise the input
  is latched (`expires = tick + hold_ticks`), the action executed once, `APPLIED`.
- The game sends one per frame with a hold of 6 ticks; 60 ticks bound how long a lost client's input moves its walker.

### 7.3 Ship-state and seat commands

| Kind | Source | Subject (header) | Payload |
|---|---|---|---|
| `UC_SEATING` (23, PR 3) | system | walker incarnation | `ship u64` (0; zero: walking), `ship_generation u32` (8), `pose u32` (12), `pose_epoch u64` (16) |
| `UC_DOOR` (24, PR 2) | actor | ship incarnation | `aperture u32` (0), `action u32` (4: 1 open, 2 close, 3 lock, 4 unlock, 5 close-and-lock, 6 open-and-unlock) |
| `UC_LIFT_CALL` (25, PR 2) | actor | ship incarnation | `lift u32` (0), `stop u32` (4) |

Every other byte zero. `UC_DOOR` and `UC_LIFT_CALL` have lanes and receipts (`APPLIED` or `DENIED`, result 0); a bound
session requires their lane to be its actor's walker. `UC_SEATING` follows §6.1 (no receipt in a bound session; refused
from callers there; accepted with a receipt in an unbound session and ingested through the system path from a corpus).

### 7.4 Publication (PR 2)

- Walkers appear in entity views and `UcMotion` like any entity (feet, velocity, orientation).
- **`UcWalker`** (176 bytes, entity id order): `size u32` (0), `version u32` (4), `entity u64` (8), `generation u64`
  (16), `mode u32` (24), `stance u32` (28), `facing u32` (32), `grounded u32` (36), `pose_epoch u64` (40),
  `discontinuity u64` (48), `transition_seq u64` (56), `jump_seq u32` (64), `ladder u32` (68), `ladder_h_mm i64` (72,
  floor), `seat_ship u64` (80), `seat_generation u32` (88), `seat_pose u32` (92), then the descriptor: `kind u32` (96,
  0 outside Transition), `ref u32` (100), `variant u32` (104), `duration u32` (108), `start u64` (112), `p0_mm[3] i64`
  (120), `p1_mm[3] i64` (144), `facing0 u32` (168), `facing1 u32` (172). Absent parts publish as zeros; the descriptor's
  positions are floor millimetres (presentation precision).
- **`UcLiftState`** (80 bytes, ship then lift order): `size`, `version` (0, 4), `ship u64` (8), `generation u32` (16),
  `lift u32` (20), `phase u32` (24), `at u32` (28), `dest u32` (32), `blocked u32` (36), `start u64` (40), `until u64`
  (48), `offset i64` (56, s-units from the rest stop along the axis, in the ship's frame), `vel i64` (64, v-units, the
  ship's frame), `queue u8[5]` (72), reserved (77–79). Every lift of every live ship (≤ 4,096).
- **`UcAperture`** (48 bytes): `size`, `version` (0, 4), `ship u64` (8), `generation u32` (16), `aperture u32` (20),
  `collision_open u32` (24), `effective_open u32` (28), `locked u32` (32), `deferred u32` (36), `since u64` (40). Only
  apertures not in their initial state (≤ 65,536). Unreal presents mapped doors from it.
- `UcStatus` v3.4 (96 bytes) appends `walk_carry_refusals`, `walk_overlaps` and `registrar_skips` (`u64` each).
- `UcBuffers` v3.4 (184 bytes: F6's 136 plus three pointer, capacity and stride triples) and `UcPublication` v3.4
  (152 bytes: `walker_count`, `lift_count`, `aperture_count`, reserved). The three arrays are covered together; mixed
  coverage is `UC_INVALID`. Layout asserts in Rust and C.

### 7.5 Walking samples (PR 3; re-sets the register's deferred row)

A **sample** is produced by the host of the walker's own session from canonical state (never by Unreal), and is not
canonical itself. Phase 1 has one session (§2.1): samples name the session's own frame ids (never reused within a
session, F1's frame allocator, so a re-created ship has a new frame id) and its ticks.

**`UcWalkSample`** (112 bytes): `size u32` (0), `version u32` (4), `actor u64` (8), `entity u64` (16), `generation u32`
(24), `frame u32` (28), `membership u64` (32), `pose_epoch u64` (40), `tick u64` (48), `pos_mm[3] i64` (56, floor),
`vel_mm_s[3] i32` (80, half away; the walker's ±2⁴⁰ v-unit bound is ±18,325,000 mm/s, so it never saturates),
`facing u32` (92), `mode u8` (96), `stance u8` (97), `grounded u8` (98), `flags u8` (99: bit 0 a support change or snap,
bit 1 a pre-step sample), `discontinuity u32` (100, the low 32 bits; equality only), `seq u32` (104), reserved `u32`
(108). `seq` counts the actor's samples from 1 **across walker generations** (one rule: it never resets within a
session; finding r4-13), checked (at `u32::MAX` the host stops emitting, counted).

**Rate** (Declared). Each tick `k` the host evaluates **every trigger independently** (finding r4-3):
- **scheduled**: `k − last ≥ 3` (at least 20 Hz);
- **change**: the frame, membership, pose epoch, mode, stance, generation or discontinuity changed;
- **support**: the support changed or the feet's vertical adjustment of §4.6 is nonzero;
- **dead reckoning**: `e = p_k − (p_last + v_last · (k − last))`, exact s-units, both in one frame (a frame change is
  a change trigger), per-axis rejection then `|e|² > (9 · 10⁷)²` (25 mm) in `i128` (`|e| < 2⁴⁵`, §10.2).
It emits when any holds. **The pre-step sample:** when the support or dead-reckoning trigger holds at `k` — **whether or
not a scheduled send is also due** — and the tick `k − 1` state was not sent, the host first emits the tick `k − 1`
state (flag bit 1), then tick `k`'s. So any velocity step or snap lies inside one tick's Hermite segment. At most two
samples per tick; ≤ 120 × 112 B = 13.4 kB/s worst, typically 2.4 kB/s.

**The ring.** The host posts each sample to the registrar (`Registrar::post_walk`, non-blocking). Per actor the
registrar keeps the **last 32 samples** by `seq`; a sample whose `seq` is not above the newest kept is dropped as stale
(counted). Attaching an actor clears its ring (a fresh session starts from `seq` 1; Phase 2 carries streams across
sessions, §16). A `UC_BUSY` post is retried next tick before newer samples (the host keeps up to 32 unposted; beyond
that the oldest is dropped, counted, and the gap shows in `seq`). `uc_registrar_walk_samples(actor, after_seq, out,
capacity, stride)` (new) returns, in order, the kept samples with `seq > after_seq`, and `gap = 1` when the oldest
returned is not `after_seq + 1`.

### 7.6 The observer (PR 3; verification; `ucsim/src/observer.rs`, non-canonical)

- **In the sender's session** (Phase 1): it polls `uc_registrar_walk_samples` once per tick with the last `seq` it
  consumed, through a delivery channel that makes a sample visible `δ` ticks after its `tick` (channel A: δ uniform in
  60–140 ms, seeded, reordering allowed and resolved by `seq`; channel B: 20–400 ms with 5 % of polls skipped).
- **Display time** = now − 200 ms (12 ticks). With two kept samples bracketing it and no change of generation,
  discontinuity or pose epoch between them, cubic Hermite on positions with their velocities. When their frames differ,
  the older one is converted into the newer one's frame with the session's frame link at the older sample's tick
  (position `p_s + R r`, velocity `v_s + R v + Ω × R r`), from a link history of the last 64 ticks; a missing link, a
  gap or a change of generation, discontinuity or pose epoch: no interpolation, the newer sample is shown from its tick.
- **No newer sample**: dead reckoning from the newest by its velocity for at most 6 ticks, then hold.
- **Error** at every display tick of continuous traversal: the Euclidean distance from the sender's canonical feet at
  that tick, in its frame. Ticks within 3 after a discontinuity or generation change are reported apart.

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

### 8.2 Fixed caps and the byte metric

| Structure | Container | Cap | At the cap |
|---|---|---|---|
| actors (watermark, `max_admitted`, pose, last sample `seq`) | `BTreeMap<u64, ActorRow>` | 1,024 | attach refused `UC_FULL` |
| request rows (admission, request and terminal in one row, no heap inside) | `BTreeMap<(u64, u64), RequestRow>` | 128 per actor (64 decided + 64 pending), so 131,072 | new request `UC_FULL` |
| queued undelivered requests (all actors) | `sync_channel(128)` and a `VecDeque` reserved at 128 at creation | 128 (`UC_QUEUE_CAPACITY`) | `UC_FULL` |
| lease rows (no heap inside) | `BTreeMap<Resource, Lease>` | 65,536 | claim or set `UC_FULL`; a destroyed ship incarnation's rows are F9's to release and reclaim (WP-F1 §6) |
| seat-catalog rows | `BTreeMap<_, Seat>` | 65,536 | registration refused `UC_FULL` |
| a catalog batch (both `uc_registrar_create` and `uc_registrar_seats`, and F9's keyed catalog call) | checked **before** any allocation | 256 specs per call (finding r4-17) | `UC_INVALID`, nothing allocated |
| ring per actor | `VecDeque<UcWalkSample>` reserved at 32 at creation, never grown | 32 | oldest dropped |

Leases are never reclaimed by F8, because forgetting an epoch would break fencing; they count against the cap.

**What `bound_bytes` measures**: **requested bytes**, the sum of the sizes the registrar's code requests from the
global allocator and has not freed; not allocator metadata, fragmentation or physical memory. Two quantities, each a
`const` derived in code from `size_of` and the caps:
- **retained**, between operations: each `BTreeMap` of at most `N` entries holds at most `⌊N ÷ 5⌋ + 1` nodes (std's
  B-tree keeps every non-root node at least `B − 1 = 5` entries full), each at most an internal node's size
  (`8 + 2 + 2 + 11 · size_of(K) + 11 · size_of(V)` padded, plus 12 edge pointers); each reserved buffer at its capacity;
  the channel's buffer and bookkeeping (measured once at creation and added as a constant); the `Registrar` struct;
- **peak**, during one operation: retained plus that operation's scratch, each bounded before it is allocated: the
  expiry pass's keys (≤ the lease cap; a `Vec` of capacity at most twice its length), a catalog batch and its validation
  map (≤ 256 specs each), a read list (≤ its count, itself ≤ the live entities read).
Phase 1 has one caller per registrar operation at a time (one session; the tests' second session runs in turn), so
scratch of concurrent callers is not summed; concurrent multi-caller scratch is Phase 2's (§16). With the caps above,
retained is about 70 MB and peak about 72 MB (the tests print both).

**How it is checked.** A counting global allocator in the registrar's test binary attributes requested bytes to the
registrar: every structure filled to its cap, emptied and refilled in adversarial orders, keeps retained ≤ its bound
between operations and peak ≤ its bound during each; simultaneous expiry of every lease at full occupancy with capacity
refusals stays within peak; oversized batches (257 specs) through both public catalog calls allocate nothing; the hour
test (§8.3) checks both at every tick. A toolchain whose B-tree or channel breaks the derivation fails these tests. No
allocator or physical-memory ceiling is claimed.

### 8.3 Proof

A Rust test runs 216,000 ticks (an hour) with 64 actors attaching, detaching and reattaching in turn, ship incarnations
created and destroyed every few seconds with their seats claimed, renewed, released and expired, pilot seats with
flight control, delayed lower ids, more than 64 decisions inside one window, retries on both sides of each boundary,
and samples every tick, under the counting allocator: every count stays within its cap, retained and peak within their
bounds; retries inside the guarantee return the original outcome, outside it `UC_RETIRED`; every non-retry outcome
equals a reference registrar without retirement or caps where no cap refused. The in-game hour run is §11 PR 4.

## 9. Unreal (PR 4)

### 9.1 Prerequisites and ownership

PR 4 starts after F9's session-content, identity and seat-key parts have merged: the game's session created with the
scenario bundle, placed ships created by `Create` with `(id, generation)` stamped, and seat and flight-control
resources keyed by the incarnation with each seat's pose ordinal and pilot flag in the catalog (WP-F1 §6, F9's). F8
does not implement them; PR 3's registrar tests run against F9's keys once merged, and before that against a test
catalog of the same shape. F11's walk-out on the route uses F8's PR 4 with F9's route session. The viewer (no `ucsim`)
keeps CharacterMovement.

### 9.2 The walker driver, the start pose and first person

- **Extension point** `ISCWalkerDriver` (`plugins/SCBridge/Source/SCBridge/Public/SCWalkerDriver.h`, Runtime module, no
  game dependency): with a driver installed, `ASCFirstPersonCharacter` sets CharacterMovement to `MOVE_None`, makes its
  capsule query-only, and takes its transform from the driver each frame.
- **The start pose** (PR 2's data path; finding r4-16). The scenario definition gains `player.start_seat`: the `Seat`
  pose id of a placement (`{"placement": <n>, "seat": "<pose id>"}`); the walker starts standing at that seat's exit
  end. `c2_hangar` names the C2's pilot seat, `phase1_route` the Golem's (§5.3). (The hangar-waypoint alternative is
  dropped: its labels come from scene-manifest entities, panels and inventory records that no pack carries.) Prep runs
  `scviewer scenario-start` (new, archive-free, in PR 2 with the probe it uses): it takes the seat's exit end from the
  `interior` section, grounds it with §4.6's probe on the bundle, **rounds the feet to `UC_CREATE`'s millimetre** (up in
  z, so it never sinks), checks the standing capsule at that millimetre pose clear (§4.5's start contact), and writes
  `player_start` (placement index, feet in mm, facing in µdeg) into the prepared record, checked by `scenario-verify`.
  The driver creates the walker with `UC_CREATE` at that pose in the placement's ship frame (resolved by its stamped
  identity). No Unreal collision query or `Place` takes part. A respawn is a `Place` at the same pose.
- **Input.** One `UC_WALK` per frame (the camera's yaw converted into the walker's current frame as the facing, move
  axes, gait from the keys with the actor's default, the jump sequence, crouch, the use key's `MountLadder` for the
  aimed ladder; hold 6 ticks; the next admissible tick); in scripted runs (`/sim/walk`) the script's tick-stamped
  intents for their stated ticks instead, independent of the frame rate.
- **Presentation**: the walker's frame resolved to the ship actor or the environment level, the feet interpolated
  between the two latest published ticks (≤ one tick behind), the facing on the body, the camera at the stance's
  `viewOffset` (or the body's camera joint, as today) with mouse pitch and yaw applied directly to the camera.
- Retired in the game under the driver: the CMC walking profile, `FindCapsuleSpot` and `ResolveSpawn` as sources of
  positions (only automation teleports, as explicit test inputs, use them), fall recovery, the noclip offer (a debug
  `Place`).

### 9.3 Lifts and doors under the driver

- **Lifts** (finding r4-1). A press of a lift button or a floor-panel stop sends `UC_LIFT_CALL` for that stop at once;
  no lift grant is claimed under the driver. `FSCLift`'s queue, door choreography, ground sweep and profile are not used:
  the carriage, its gate, landing doors and gateway hatch are presented from `UcLiftState` and `UcAperture`, effect
  triggers and sounds follow the published phase and leg, `LIFT_GROUND_CONTACT` is logged from the published offsets.
  N5b's lift sharing through the registrar is not used for mapped lifts (Phase 2, §16). The viewer keeps `FSCLift`.
- **Mapped doors** (finding r4-4). Under the driver a mapped door's order goes through §6.1's access check and is sent
  as `UC_DOOR`; its rig is presented from `UcAperture`. For mapped doors the game **does not** use N5b's registrar write
  (`OrderShipDoor`'s `WriteAt`), its post-grant correction (`SCShipLinkDoors.cpp:692`: the corrective write after
  `IsDoorOpen` disagrees) or its cargo relock (`SCShipLinkDoors.cpp:833`: writes decided from `DoorwayOccupied`,
  `DoorInUse`, `IsDoorPlaying`). The cargo job instead sends `UC_DOOR` open (with unlock) when it starts and
  close-and-lock when its job ends, an explicit intent; the rules defer the close while a walker is in the doorway
  (cargo drones are presentation and not in the rules, Declared). Unmapped doors keep today's path and have no rules
  effect.

### 9.4 Ladders and seats

- The ladder runtime no longer decides to mount: auto-mount is the rules' (§6.5), the use key sends `MountLadder` for
  the aimed ladder; while the walker is in Transition or Ladder mode it plays the clip the descriptor's `kind`, `ref` and
  `variant` name (for the climb, the loop sampled at the published height's fraction of the cycle) on the body mesh,
  warped onto its endpoints and timing; it no longer moves the actor, re-places it or changes movement modes.
- The seat runtime claims on the use key and releases on the use key at once (§6.4); it plays its clips inside the
  published descriptors (enter: the enter clip; exit: Deselect, Deploy and the exit clip); SeatPending is shown with
  "Seat unavailable" until the player's next use releases; SeatHold as seated with its blocked-exit message.

### 9.5 Doors and mapping

Door rigs map to pack apertures by the contact gate's rule (`UCContactGateTests.cpp` `MapDoors`: a clip aperture by
owner and fragment, else the placement entity's name, else the nearest closed-collision centre within 25 cm), promoted
to the game at ship placement; ladders and lifts map by entity id (§3.2), seats by their pose id. An aperture with no
mapped rig stays at its initial state. The C2's 17 apertures without an Unreal door and six doors without an aperture
(WP-N6) are listed in the verification record; PR 2's reachability test shows whether any blocks an automation route,
and one that does is fixed in the writer or the mapping, never by an exception in the rules.

### 9.6 The grant subsystem, routes and tests

- `UC_POSE` samples stop (`uc.Grants.PoseEveryTicks` retired); the host posts samples.
- `/grants/state` gains §8.2's counts and both derived bounds; `/sim/walker` returns the walker's publication, sample
  counters and the observer's statistics; `/sim/walk` drives scripted input; `/sim/log` exports the session's command
  log (system commands included) for replay.
- Automation: `UnrealCitizen.Walk.{Create, Start, Input, Place, Lift, LiftCold, LiftGround, Ladder, Seat, Door,
  DoorPolicy, DoorCargo, Sensor, FrameSwitch, Observer, Replay, Independence, Golem}`; the viewer's
  `SCBridge.{Lift, Doors, Seat, FirstPerson}.*` stay green (CMC).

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
| F8-11 | the feet at the probe's contact point height `c_z` | stage 3 | nearest s-unit, half away | within the probe's span `≤ 2g + |f₁_z − f₀_z| ≤ 4 m + 2⁴¹` s-units |
| F8-12 | facing re-projection `atan2` → µdeg | at a relocation | half away, mod 360° | — |
| F8-13 | lift offset `s(n)` | per lift per tick | floor (rising pieces), ceiling in the subtracted falling piece | `L < 2⁵⁴`, `n ≤ 2²⁰`: products < 2⁹⁵ |
| F8-14 | ladder target `speed · rise · 60 ÷ travel` v-units, step `accel · rise ÷ travel`, sprint scale `÷ 10⁶`; `rate += clamp(target − rate, ±step)` | targets once per ladder; the clamp per tick | half away; the clamp exact | admitted operands (§3.4): products < 2⁸⁰ |
| F8-15 | transition position and facing | Transition mode | floor | `|p1 − p0| ≤ T_MAX < 2³⁶` per axis, `n ≤ 2¹⁶`: < 2⁵² |
| F8-16 | sample velocity → mm/s; position → floor mm | per sample (non-canonical) | half away; floor | saturating `i32` (never reached) |
| F8-17 | the lift's ground contact: the carriage box cast's fraction → `to_offset` | at a downward departure | toward the start, then the 1 mm skin | within the leg |
| F8-18 | ladder foot variant `h mod cycle` and the dismount's composition with the climbing pose (F4 row 9 for the clip rotation) | at a dismount | exact; F4 row 9 | `|h| ≤ 10⁸` µm in s-units |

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
  | vertical adjustment of the feet | `≤ 2g + |f₁_z − f₀_z| ≤ 4 m + 2⁴¹` | §4.6, leg gap ≤ 2 m |
  | undone step-up (feet back to `f₀`) | `≤ |d|` | §4.6 |
  | transition step (and its `vel`) | `≤ T_MAX = 16 m < 2³⁶` per axis | §6.6's reach check |
  | ladder step (`rate`) | `≤ 1.2 · 10¹⁰` v-units | `ρ ≤ 2 m`, speeds ≤ 100 rungs/s, sprint ≤ 2 |
  | carriage step | `≤ 60 v ≤ 6 · 10⁹` | §6.3 |
  | support velocity | `≤ 2⁴⁰` per axis, else the move is refused | §4.6 |
  | relocation velocity | `≤ 2⁴⁰` per axis, else refused | §5.2 |
  | feet change in one tick, all causes | `< 2⁴³` s-units per axis | the sum above |

  So the samples' dead-reckoning error over at most two ticks is below `2⁴⁵` and its square below `2⁹⁰` (§7.5; both
  positions in one frame, since a frame change emits a sample), and every state the motor writes passes restore's
  checks, autonomous changes (sensors, lift phases, crossings, ground contact) included.
- **Per-axis rejection before squaring** (finding r4-7): every squared distance in F8 (ship skip, grid membership, ladder
  radii, seat reach, sensors, the lift path, dead reckoning) is preceded by an exact `i128` per-axis test against its
  bound, so its operands are below 2⁵⁴ s-units and their squares and sums below 2¹¹⁰, wherever in F4's range (up to
  2⁸⁵ s-units) the operands lie; the rebasing to `i64` millimetres happens only after it.
- **Divisors**, each with an admitted or structural lower bound: the closest approach's `e · e` (a ray with no motion
  across the axis has none: no hit unless overlapping, decided by the start contact); `6 · 10⁷` and `10¹²` (constants); `⌈√(f² + r²)⌉`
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
C2 walk (state hash every 600 ticks); a jump; a stair climb; a ramp crossing; a lift ride with the ground contact; a
ladder with both top dismount variants; a seat entry and exit; a frame switch both ways on a rolled ship; a BVH build
digest per section; the wall-interior cast.

## 11. Tests and exit checks

Each test sits in the PR that first makes its promise; restore tests of a mode sit in the PR that adds the mode.

### PR 1 — data
- The archive test (§3.5) on LIVE `4.10.201.48085`, every value it names printed.
- Codec round trips; refusal at each admission bound with the field named (the ladder's empty climb interval, illegal
  mount heights, `animationTravelDistance` 0, a played clip at speed 0, a radius below 10 mm, `airControl` or
  `airResistance` ≠ 0, a spherical environment grid); a ship without `interior`, a walker without `actor` and an
  environment without its `interior` refused; an older bundle refused.
- `environment_frames` gives `c2_hangar`'s hangar frame its grid; a world-frame grid and an `interior` grid that differ
  refuse the bundle.
- Prep writes the packs for `c2_hangar`, `golem_showcase` and `phase1_route`; digests equal on both targets.

### PR 2 — the motor and the ship states (`UC_CAP_WALK`; synthetic packs in `uc-pack`'s fixtures; real packs in ignored tests)
- **Speeds.** Each gait and direction reaches `v_des` exactly and within three ticks to 1 %: forward sprint
  432,000,000 v-units, strafe at RunFast 251,100,000, crouched forward RunFast 138,000,000; stopping likewise.
- **Jump.** The §4.3 witness tick by tick; the sequence consumed when airborne, without `useJump`, at `g_z ≥ 0`; a jump
  from a rising carriage; no jump on the tick after a relocation.
- **Steps, ledges and falls.** A step of 589,999 µm climbed and 590,001 µm refused (Stand), each **from both triangle
  orders of the tread's edge and from horizontal approach offsets of 0, 50, 100 and 120 mm** (finding r4-2); 349,999 /
  350,001 µm crouched; a 0.2 m staircase up and down at RunFast; a 0.6 m drop; a step under a low ceiling (not climbed,
  the feet back at `f₀`, the support re-validated there) and the same after the starting support moved during the tick;
  an overhang; stepping off a ledge under a low ceiling; a 0.1 m ledge; a fall at 2⁴⁰ v-units onto a floor.
- **Slopes.** Synthetic actor sections with `maxClimbAngle` 30°, 50° and 70°: ramps one integer step either side of
  each; flat → ramp → flat; a ramp edge shared by a walkable and a non-walkable triangle (walkable, whatever the order).
- **Clearance, contact at the start and grazing.** After every tick no triangle outside the overlap set is closer than
  `r − 0.5 mm`; after a hit with `t' > 0` the stated clearance; grazing travel along a wall at `|d̂ · n̂|` 10⁻², 10⁻³
  and 10⁻⁴ for 600 ticks; a capsule whose axis crosses a triangle and one inside a door slab leave in either direction;
  a touching capsule is blocked inward only.
- **Narrow phase** against the oracle (§4.5) with no grazing exception: the wall-interior hit, the long grazing miss at
  `10 mm + 1 s-unit` and its hit at `10 mm − 1 s-unit`, decided identically on both targets. **Broad phase and contact
  query** against brute force, including the C2's open ramp beyond its hull box and the carriage at the ground contact;
  **a walker near the origin and an unrelated ship at the opposite admitted extreme** (finding r4-7): the floor query
  succeeds on both targets, no overflow.
- **Stances.** Each change refused where the new capsule does not fit.
- **Commands by mode** (Walking and the cells PR 2 can reach). `UC_THRUST` and `UC_REFRAME` on a walker `DENIED`
  (result 0); `UC_CLAIM` on a walker: `UC_BAD_COMMAND` at admission in a bound session, `DENIED` in an unbound one, its
  lane receipt recovered and restored.
- **Gravity.** A ship-frame walker stands in deep space with the C2's grid, floats without one; on a rolled ship with
  its own grid; zero and tilted gravity; in `c2_hangar`'s hangar frame the source is the environment's grid.
- **Relocation and crossings.** 20 crossings down and up a synthetic ramp: exactly 20 relocations; a stationary walker
  at a grid face of a ship rolled 0°, 45° and 90° for 3,600 ticks: one relocation at most; a parent ship at 500 m/s
  rolling at 5°/s: the frame-local walk bit-identical to the stationary one; stepping out of a ship yawing at 30°/s:
  `Ω × r` in the velocity, `angular` zero, support cleared; an F5 body crossing and a ship crossing in one tick; an
  exhausted membership epoch refuses the crossing and `Place`; a refused carry stops the move.
- **Stale epochs.** Inputs for the old membership after a crossing and after a `Place`: all `STALE`.
- **Doors and sensors.** An initially open door is open from tick 0; `UC_DOOR` open blocks until `since + open_ticks`;
  close blocks at once; **a close on the exact tick a walker moves through the doorway** is deferred at stage 1 and the
  walker is never blocked by it; the deferral ends when it leaves; `locked` overrides a sensor; a sensor opens its door
  from the next tick and closes `exit_delay` after the walker leaves; a lift-bound door refuses `UC_DOOR`; a sensor and a
  multi-door lift phase on the last reserved rows; a ship `Create` beyond the reserve `DENIED`.
- **Lifts.** The plan for every tick of every C2 leg and corner cases against an exact rational oracle. The phase
  machine on the C2 from the **cold state** (Idle at the hold, doors closed, no grant): one `UC_LIFT_CALL` for the hold
  opens the gate and landing door (open collision after their clips) and the walker walks in (finding r4-1); calls
  queued and refused; Closing → Gateway → departure → Moving → Opening → Dwell → Idle with every `until` from data;
  **a new call during Gateway** leaves `dest`; zero-duration doors and a zero dwell settle within the tick; a walker in
  the path holds departure; restore in every lift phase, including a held departure and a Closing with `dest` set.
- **Ground contact.** On the landed C2 in `c2_hangar` (prepared bundle): hold → ground stops on the pad short of the
  authored stop (WP-P5's 5.966 m and `N` = 268 within one tick and the cast's rounding), the rider stays supported,
  relocates to the hangar frame and steps off onto the pad; ground → hold starts from the contact; **a contact within the
  skin** (zero travel) arrives at once; with nothing under the carriage the authored stop is used.
- **Riders.** A rider's feet follow the carriage; a ground-stop rider on a ship at rest, translating at 2 m/s and yawing
  at 10°/s: its velocity carried through the relocation and its support velocity re-derived by the next probe; a walker
  on a moving ship's exterior is carried.
- **The prepared start** (`scenario-start`): `player_start` for `c2_hangar` (the C2 pilot seat's exit end) and
  `phase1_route` (the Golem's), at millimetre precision, grounded, its standing capsule clear; `scenario-verify` checks
  it; a seat whose exit end is blocked or has no floor refuses prep.
- **Real packs (ignored, at prep).** The C2: the N4 corridor loop (39 laps); the ramp crossings in `c2_hangar`;
  reachability of every automation waypoint with scripted door and lift calls. **The Golem** on the Lorville pad of the
  route bundle: the path from its pilot seat's exit end to the hangar floor, with the frame switch.
- **ABI, checkpoint, corpus.** v3.3 and v3.4 publication callers; mixed coverage refused; the golden encoding (§2.4);
  malformed-field refusals of Walking and the ship states; new model-independent cases (`walk-*`: flat, stairs, slope,
  jump, wall, frame switch, place, door, sensor, lift, ground contact); `check_determinism.ps1` equal on both targets.
- **Bounds** (§10.2) on both targets.
- **Cost.** µs per walker-tick (release, Windows and Arch), 1,000 walkers on the C2 pack in the hold and the hangar,
  walking and turning, p99, against **25 µs** (Declared from the crowd cap of 32 per hub: 0.8 ms of a 16.7 ms tick);
  BVH build time and memory. A miss is reported and investigated before PR 3.

### PR 3 — traversal and the registrar (`UC_CAP_WALK_GRANTS`)
- **Seats.** Claim → SeatPending → Transition → Seated; release → exit Transition; expiry likewise; SeatHold until
  cleared; a claim for a destroyed or re-created incarnation, absent content, a refused link, an exhausted epoch and a
  walker 4 m plus one s-unit away: pending, never bypassed, resolved by release; `Place` refused while seated; a new
  target mid-transition.
- **Pilot controls** (finding r4-19). A latched demand has no effect while the holder's walker is SeatPending (out of
  reach), entering, exiting or in SeatHold; it acts once Seated; a release with a demand latched stops it at once.
- **Transitions.** `|p1 − p0|` of exactly `T_MAX` per axis with `D = 1` accepted, `T_MAX + 1` refused, on both targets;
  `transition_seq` at `u64::MAX − 1` starts one transition and then none.
- **Ladders.** The C2 ladder: auto-mount when moving toward it inside the radius, not when standing still, walking past
  or away, not within the remount delay (across a restore taken during it); the top approach with `approachAngle` 0;
  `MountLadder` accepted and refused; the nearest of two eligible ladders; the climb at the scaled rates; the **reachable
  top variant on the unchanged C2** (left foot of the right exit) ending on the top deck; **both compositions** on two
  admitted fixtures whose thresholds fall on either side of the half-cycle (finding r4-12); a blocked exit falls through
  or stays; the bottom dismount; restore in Ladder and Transition modes and while braking.
- **Commands by mode**, the remaining cells (Ladder, Transition, the seat modes), with restore in each.
- **Latest state and its guarantee** (§6.1). Skipped reads (1 to 600 ticks), delayed delivery, a seat claimed and
  released between reads, a pilot handoff with a pending demand: the bound session equals an unbound session fed the same
  system commands, ingested from the corpus through the system path, at the ticks the bound one applied them; the
  stated consequences asserted on positions and modes. **Events**: a full caller queue with a pilot and a seating change
  for every live entity in one tick, near watermark exhaustion (F6's bound holds).
- **Samples and ring.** The rate rule's triggers each alone and together; **the grounded sprint reversal** (forward
  sprint, then backward sprint on the third tick: positions 0, 120, 240, 185 mm) at each of the three send phases
  through the actual ring: the pre-step sample is emitted even when the scheduled send is due, and the observer's error
  stays under 50 mm at every display tick (finding r4-3); a 200 mm step at each phase likewise; `seq` continues across a
  walker re-creation, with a slow observer, gaps and discontinuities as defined; attaching clears the ring; `UC_POSE`
  refused under `UC_CAP_WALK_GRANTS`.
- **Observer.** Through the ring with channel A, over the scripted C2 traversals (corridor loop, ramp switch both ways,
  lift both ways with the ground stop, ladder up and down, seat in and out) and a staircase: **maximum error ≤ 50 mm at
  every display tick of continuous traversal**, per traversal p50/p99/max; channel B for the stale and gap counters; a
  moving-frame case for the velocity conversion.
- **Retention.** §8.2–8.3; the arbitration corpus re-baselined for the retired `UC_POSE` samples, each change reviewed
  with the rule change (WP-N2).

### PR 4 — Unreal (F0's exit check; `viewer/verification/WP-F8.md`)
- **Automation green** on `c2_hangar`, from the prepared start: door (the rear ramp closed, opened, walked through), a
  sensor door walked through, the full `c2-lift.ps1` sequence ported to the driver (the cold first press at the hold
  opening the doors, walk in, Top Deck, walk out, send down, call back, ride down, Exit Ship through the belly hatch to
  the ground contact, step off onto the pad, call from the ground, ride up), ladder (walk-in auto-mount at the foot,
  climb, top exit), seat (enter the pilot seat, stand up, floor contact); end positions recorded; the viewer's suites
  green.
- **Golem walk-out on the route** (`phase1_route`, the Golem placed landed on the Lorville pad until F11 flies it there;
  the walker created at the prepared start): seat, stand up, walk out through the Golem's own exit to the hangar floor;
  the frame switch Golem → hangar with zero stale applications.
- **Frame switch.** 20 ramp crossings: 20 relocations, 20 increments, **0 stale applications** (§5.4's measure), no
  duplicate or missed crossing.
- **Observer.** The Rust observer in the game's session on its ring with channel A during the automation and a 10-minute
  corridor loop: **≤ 50 mm** at every display tick of continuous traversal.
- **Replay.** The session's exported log, ingested by `uc-bot` (system commands through the system path), reproduces
  every live state hash.
- **Independence through the live path.** The automation's intents scripted with their ticks and sent through the live
  driver, grant subsystem and host in four runs: 60 fps; a fixed 30 fps; 60 fps with Unreal's walking collision, the
  light-area test, `DoorInUse`, `DoorwayOccupied`, `StandingClear` and `LiftPathObstacles` disabled and the Unreal
  capsule offset by 30 cm; 60 fps with door, lift and seat clips at half speed. With a fixed registrar delay and **zero
  skipped reads** asserted, the canonical state hashes and **the command logs** of the four runs are equal; any
  difference names the first differing command. Among the intents: a manual close with a walker in the doorway, an
  inside-use order, **a door whose local clip fails to play** (no corrective write follows, finding r4-4) and **a cargo
  job's open, unlock, close and relock** with the clip speed and the doorway occupancy changed.
- **Registrar.** `registrar_skips` reported over the automation and the hour run.
- **Registrar over an hour.** Scripted play (the corridor loop; a door and a lift cycle every minute; the seat every five
  minutes with renewals) plus a second PIE client attaching and detaching every ten minutes and a Garage ship re-created
  every five: `/grants/state` every minute; **every count within its §8.2 cap at every sample**, and after each Garage
  re-creation and each reattachment the counts return to their **post-reclamation baseline** (the same counts after
  the same events earlier in the hour) (finding r4-17); private bytes reported (the byte metric is §8.2's, measured by
  the Rust hour test).
- **Cost and feel.** The driver's game-thread cost (≤ 1 ms p99), input-to-display latency; the owner walks the C2
  (§13 Q3).

## 12. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance | Disposition |
|---|---|---|---|
| Walking samples (re-sets the deferred row) | `UcWalkSample` 112 B in the session's frames and ticks; ≥ 20 Hz, on any epoch, mode, stance, generation or discontinuity change, on a support change or snap and when dead reckoning is off by > 25 mm, every trigger evaluated each tick, with the pre-step sample; ≤ 2 per tick; velocity in mm/s; a 32-sample ring per actor by `seq` (continuing across walker generations, cleared at attach) | **Declared** (N4's velocity recommendation) | adopt for Phase 1; Phase 2 adds cross-session streams |
| Registrar retention (re-sets the deferred row) | watermark retirement after 1,200 ticks or beyond 64 decided per actor; `UC_RETIRED`; §8.2's caps (1,024 actors, 128 rows each, 65,536 leases and catalog rows, 256 specs per catalog call before allocation); requested bytes, retained and peak, derived and measured | **Declared** | adopt for the test registrar; `persistd` replaces it in Phase 2 |
| Single session | walkers, their ships' doors and lifts in one session; mapped doors and lifts as session commands without the registrar; seats and pilot through the registrar | **Declared** (WP-F0's single-session gate) | Phase 2 revisits (§16) |
| Registrar latest state | `UC_PILOT` and `UC_SEATING` from the latest state when read, one per entity per tick; replay exact (system-path ingestion); skipped reads counted; no reconstruction | **Declared** | adopt for Phase 1 |
| Intents only, and door access | Unreal sends walk input, ladder mounts, `Place`, door orders, lift calls and seat requests; every timing and geometry decision is the rules'; door access on registry facts, the canonical lock and canonical membership; no presentation-driven door correction or cargo relock for mapped doors | **Declared** (amends §3's boundary statement) | adopt |
| Walker stances | first matching rows for Stand (`Stand_NoWeapon`), StandArmed, Crouch, Ladder, Seated; unarmed in Phase 1 | values **Sourced** (`sub_142f32530`); selection **Declared** | pending owner Q2 |
| Capsule reading | radius `size[0]` (≥ 10 mm), half-segment `size[2]`, centre `heightCollider`; extents in record order; `size[1]`, `pivot`, `groundContactEps` unused | names **Sourced** (`sub_145b86550`, `sub_145a0aa40`); reading **Declared** | adopt; revisit on an in-game capture |
| Leg gap and steps | the rise to the probe's actual contact point at most `g = hc − h − r` (590 / 350 mm); swept vertical adjustment; an obstructed step-up undone and the support re-probed at `f₀` | **Declared** | pending owner Q3 (feel) |
| Ground probe | sphere of radius `min(spread) ÷ 2`, swept once from `max(f₀, f₁) + g` to `f₁ − g` (grounded) or `f₁` (airborne); the contact group walkable if any member is, independent of order | **Declared** | adopt |
| Walkable slope | the actor's `maxClimbAngle` per triangle; `minFallAngle`, `minSlideAngle` unused | value **Sourced** (`sub_145b7d3b0`); test **Declared** | adopt |
| Velocity law | grounded exponential approach at `inertiaAccel`/`inertia` (50/s), jump inherits the support, gravity from the next tick; airborne gravity only (`airControl`, `airResistance` admitted only at 0); ±2⁴⁰ v-unit saturation | rates **Sourced**; law **Declared** | pending owner Q3 |
| Gaits and scales | six gaits, default `FastRun`; direction classes; zero-speed fallback; slope scale 0 required | values **Sourced**; selection **Declared** | adopt |
| Jump | `√(2 |g_z| jumpHeight)`, sequence-consumed, Stand or Crouch, `g_z < 0`, not on the tick after a relocation | height **Sourced**; law **Declared** | adopt |
| Contact rules | 1 mm skin backed off along the normal's projection; 4 slide iterations; a refused carry stops the move; penetrated triangles (deeper than 0.5 mm) left out, touching ones block inward by a motion-independent normal; cylinders and spheres by closest approach with exact decisions in a 10⁻⁶ mm band; per-axis rejection before every squared distance | **Declared** | adopt |
| Support velocity | the support point's velocity carried into the walker's frame through the member's links; support cleared at every relocation | **Declared** (F4's link algebra) | adopt |
| Walk input and commands by mode | hold 1–60; cleared at expiry; fenced by frame, membership, pose epoch; move survives a crossing, facing does not; §2.3's table, plain `DENIED` results; F1's test-seat commands keep `trusted_ok` | **Declared** | adopt |
| Walker order and authority | walkers after ships and lifts; no walker–walker contact | **Declared** | Phase 2 revisits |
| Walker relocation and membership | point velocity, `angular` 0, facing re-projected, support cleared, one checked increment per relocation; entry and exit on the ship's capsule; one ship crossing per tick after F5's | **Declared** | adopt |
| Ship and environment grid gravity | a ship frame's own nonzero, non-inheriting grid gravity over the whole frame (amends WP-F5 §3.1); an environment's own grid (box or whole frame; spheres refused) for `environment_frames` (amends WP-F4 §6) | values **Sourced** (`sub_142785270`, `sub_142987550`; F3's extractor); extent **Declared** | adopt |
| Zero and tilted gravity | `g_z ≥ 0`: airborne, no probe; tilted: upright capsule, horizontal part ignored when grounded | **Declared** | adopt (no route case) |
| Doors and sensors | `UC_DOOR` orders; effective = ordered or an unlocked rules demand; settled from tick 0; open collision once the clip ends; a close blocks at once unless a walker is in the doorway when it is decided (stage 1 or 6); sensors by capsule AABB with their exit delay; rows reserved at `Create`; hangar doors fixed | durations, sensor boxes and delays **Sourced/Read**; timing **Declared** | adopt |
| Lift phase machine and plan | calls as session commands; the queue (5), the shared open operation for a current-stop call and an arrival, a committed destination from Closing, nearest-in-direction choice, door and gateway phases, `OpenWaitTime` dwell, settling within the tick, the departure check, the ground contact (zero travel arrives at once), the discrete trapezoid; `QueueWaitTime`, `IdlingPeriod` unused; riders by support; no pushing | `MaxSpeed`, `EasingDistance`, `OpenWaitTime` **Sourced**; logic, shape, ground contact **Read** (WP-P5); the rest **Declared** | adopt |
| Seats and pilot controls | claim and release on the use key; SeatPending until resolvable within 4 m; SeatHold on a blocked exit; linear transitions; a pilot's demand acts only while its walker is Seated in a pilot seat (amends WP-F4 §3) | durations, endpoints **Read**; the rest **Declared** | adopt |
| Ladders | the runtime's reading and order: the end by half height, the `radiusOffset` approach point, angles ≤ 0 disabled, the nearest eligible, the dismount tried at the advanced height with the foot variant by phase, exits in order with a clearance check, then the ceiling; the sprint scales; auto-mount by the rules; remount delay in state | **Read** / **Declared** | adopt |
| Transition reach and counters | `T_MAX` = 16 m per axis; `transition_seq` and `discontinuity` `u64`, checked | **Declared** | adopt |
| `Place` | a relocation with one increment and a discontinuity; Walking and Ladder only | **Declared** | adopt for Phase 1; cheat checks in Phase 3 |
| Prepared start | `player.start_seat` resolved at prep by `scenario-start` to a grounded, clear millimetre pose in `player_start` | **Declared** | adopt |
| Walker admission and reserved capacity | §3.4; 65,536 aperture and 4,096 lift rows reserved at ship `Create` | **Declared** | provisional → Phase 3 (as F1's limits) |
| Broad phase | median-split BVHs (per section with both aperture endpoints, per carriage translated), ≤ 8 per leaf, ≤ 2²⁰ triangles per section; a ship skipped per axis by its full contact reach | **Declared** (outcome-neutral) | adopt |
| ABI v3.4, encoding 5, checkpoint v7 | commands 22–25 (`UC_WALK`, `UC_SEATING`, `UC_DOOR`, `UC_LIFT_CALL`); `UcWalker` 176 B, `UcLiftState` 80 B, `UcAperture` 48 B, `UcStatus` 96 B, `UcWalkSample` 112 B; `UC_CAP_WALK` (PR 2) and `UC_CAP_WALK_GRANTS` (PR 3); `RULES_VERSION` 5; F6's event bound unchanged | **Declared** | adopt |
| Rounding | rows F8-1 to F8-18 | **Declared** | adopt |
| Verification | observer in the sender's session: 200 ms delay, Hermite, channels A and B; 50 mm at every display tick; 25 µs p99 per walker-tick | verification only | — |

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
| Capsule reading; `size[1]`, `pivot`, `groundContactEps` unused | 3.1.2 | the client reads them otherwise | another capsule or ground tolerance | PR 1 archive; PR 2 stances |
| Step limit on the contact point; undone obstructed steps | 4.6 | the client steps lower; a step under a low ceiling | climbs up to 590 mm; an obstructed step costs the tick's horizontal move | PR 2 steps |
| Ground probe sphere and contact groups | 4.6 | the client's spread probes differ | edge and ledge support differ at the margin | PR 2 ledges, slopes |
| Inertia and jump laws; no air control or drag (refused unless 0); saturation | 4.3, 10.2 | the client's step differs; a long fall | acceleration within ~50 ms; 526 mm apex; a numeric terminal speed | PR 2 speeds, jump, bounds |
| Zero and tilted gravity | 4.8 | zero-g or tilted gravity | floats; upright capsule | PR 2 gravity |
| Unarmed stances | 3.1.1 | a drawn weapon | the capsule centre 1.10 m instead of 1.05 m | PR 1 |
| Single session, no walker contact | 2.1, 4.1 | a second session; crowds | nothing is shared; walkers pass through each other | PR 4 replay |
| Commands by mode | 2.3 | F1's commands on a walker; `Place` while seated | plain `DENIED`, or `UC_BAD_COMMAND` at a bound admission for the test seat | PR 2, PR 3 |
| Contact rules | 4.5 | a door closing on a walker; grazing travel; long grazing passes | never stranded, may pass through what it penetrates; grazing keeps less than 1 mm but never penetrates 0.5 mm; exact decisions in the 10⁻⁶ mm band | PR 2 clearance, narrow phase |
| Failed carries stop the move | 4.4, 4.6 | a link refusing a carry | the walker stands still that tick | PR 2 relocation |
| Support cleared at relocation | 5.2 | every crossing | one airborne tick; no jump on that tick | PR 2 jump, relocation |
| Latest registrar state, no reconstruction | 6.1 | skipped reads | effects later by the skips; a claim and release missed together leave the walker walking | PR 3 latest state |
| Intents only; door access; no corrections, cargo by intent | 6.1, 9.3 | the game's former checks; an order within a tick of a crossing | presentation cannot change outcomes; such an order may be judged on either side; a close may cut through a cargo drone | PR 4 independence |
| Latched move across a crossing | 4.2, 5.4 | every ramp crossing | up to 6 ticks with the carried facing | PR 2, PR 4 |
| Door timing; deferred close; sensors by AABB; hangar doors fixed | 6.2 | a door mid-clip; a walker in a closing doorway; a capsule near a sensor corner | closed while moving; a close waits for the doorway; a sensor may trigger early by the AABB's slack | PR 2 doors |
| Lift machine: no batching, settling, zero travel, no pushing | 6.3 | the client's batching; zero-duration data; a contact within the skin; a walker in the path | timing differs by the plan and the missing batch wait; departure waits for a clear path | PR 2 lifts |
| SeatPending, SeatHold, linear transitions, pilot controls only when Seated | 6.4, 6.6 | unresolvable seats; blocked exits; a pilot not yet seated | held until the player's release; observers see lines; no flight until seated | PR 3 seats, pilot |
| Ladder order and variants; subset | 6.5 | the C2's threshold phase; jump-off, slide | only the left-foot right exit on the C2; not available | PR 3 ladders |
| Transition reach and counter exhaustion | 6.6, 2.2 | beyond 16 m; `u64::MAX` | the transition does not start; `Place` refused | PR 3 transitions; golden bytes |
| Prepared start from a seat | 9.2 | a scenario wanting a hangar waypoint | not available (a seat only) | PR 2 start |
| Samples, ring, attach clearing | 7.5 | busy registrar; slow observers; re-creation; a new session | gaps by `seq`; a new session restarts the ring | PR 3 samples |
| Retention, caps and the byte metric | 8 | a late retry; churn beyond caps; oversized batches | `UC_RETIRED`; `UC_FULL`; `UC_INVALID`; requested bytes, not allocator footprint | PR 3 retention |
| Unused fields (`Mass`, `maxVelGround`, `timeImpulseRecover`, `minFallAngle`, `minSlideAngle`, `size[1]`, `pivot`, `groundContactEps`, `QueueWaitTime`, `IdlingPeriod`) | 3.1, 6.3 | a later package needs them | carried and validated, no effect | PR 1 archive |

## 15. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kinds 7 `actor` and 8 `interior` (vehicles and environments); requirements; `actor-pack` |
| 1 | `WP-F0-phase1-plan.md` "Required sections", row F8 | a ship and an environment require `interior`, a walker `actor` |
| 1 | `WP-F4-flight-rules.md` §6 (the environment-frame fallback) | `environment_frames` gives each environment frame its `interior` grid |
| 1–3 | `docs/04-persistent-universe.md` §4 | each PR's rows of §12 |
| 2 | `WP-F1-entity-registry.md` §1, §3, §4 | `Kind::Walker`; encoding 5, checkpoint v7; ABI v3.4 (`UC_CAP_WALK`, `UC_WALK`, `UC_DOOR`, `UC_LIFT_CALL`, the walker create, `UcWalker`, `UcLiftState`, `UcAperture`, `UcStatus`); the commands-by-mode table |
| 2 | `WP-F5-gravity-atmosphere.md` §3.1 | the ship-frame grid row |
| 2 | `WP-F10-scenario.md` (definition and prepared record) | `player.start_seat`, `player_start`, `scenario-start` |
| 2 | `docs/04-persistent-universe.md` §2.2, §3 | walking is the Rust motor; Unreal sends intents only; door access on canonical facts; the `TG_PostPhysics` hook no longer samples a CMC pose in the game |
| 3 | `WP-N5-fenced-grants.md` (N5b contract) | `UC_POSE` retired under `UC_CAP_WALK_GRANTS`; the ring; retention, `UC_RETIRED`, `UC_FULL` caps and the catalog batch cap; mapped doors and lifts leave the registrar under the driver; the seat order |
| 3 | `WP-F1-entity-registry.md` §3 | `UC_CAP_WALK_GRANTS`, `UC_SEATING`, the system-path corpus ingestion |
| 3 | `WP-F4-flight-rules.md` §3 | a demand acts only while the holder's walker is Seated in a pilot seat |
| 3 | `WP-F6-quantum-leg.md` §8.1 (the event bound's derivation) | registrar transitions include `UC_SEATING`, at most one per live entity per tick; the bound is unchanged |
| 4 | `WP-P5-lifts.md`, `WP-P6-seats-ladders-boarding.md` | under the driver: lift presses sent as `UC_LIFT_CALL` and the lift presented from the rules; mapped doors by `UC_DOOR` without registrar writes, corrections or cargo relock; ladders and seats present descriptors |
| 4 | `WP-F0-phase1-plan.md` rows F8 and F11 | the exit check as measured; the walk-out is the Golem's into the Lorville hangar |

## 16. Out of scope, and the Phase 2 follow-ups

- **Multi-session play, a named Phase 2 follow-up ("walking across sessions")** (removed from F8 in round 4; each was a
  source of review findings, none is needed by F0's single-session checks):
  - shared ship incarnations and registrar-lifetime identity across bound sessions, with placement ownership and stale
    registration rejection (finding r4-5). Consequence: two sessions placing the same ship each have their own copy;
    seat and flight keys are F9's per-session incarnation keys;
  - door and lift sharing between clients for mapped doors and lifts (N5b's registrar paths). Consequence: under the
    driver, another client neither sees nor drives this session's mapped doors and lifts through the registrar; the
    viewer and unmapped doors keep N5b's behaviour;
  - cross-session sample streams, registrar clocks and frame identities (findings r3-16, r4-6, r4-13). Consequence: a
    new session restarts its actor's ring; observers are in-session verification tools;
  - concurrent registrar callers' scratch in the byte metric (finding r4-17). Consequence: the peak bound assumes one
    operation at a time.
- Walker–walker contact, on-foot combat, armed stances, prone, swimming, zero-g traversal and EVA, mantling and ledges,
  sliding, fall damage.
- Walking on terrain or a city, hangar → body walking, the hangar's ship and personnel elevators, hangar doors in the
  rules; hangar-waypoint starts.
- Witnessing and server replay of walkers (Phase 3); cheat checks on `Place`.
- Ladder jump-off, slide and mid-ladder exit; the old runtime's Unreal re-placement of a blocked dismount; lift bends;
  carriage grids; the lift's `QueueWaitTime` batching.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f8-brief-terra1.md`) | 16 (11 P1, 5 P2) | Revised (r2). **1** the lift plan replaced by a discrete trapezoid with integer ramp and plateau ticks, `s(0) = 0`, `s(N) = L`, monotone, peak and acceleration bounds, C2 values and corner-case tests; legs are never interrupted (§6.3). **2** the Walking tick written step by step: `vel ← u + v_sup` always, the jump consumed by sequence in every case, no gravity on the takeoff tick, the witness tick by tick and a jump from a rising carriage (§4.3). **3** seats, doors and lifts keyed exactly by `(kind, ship, generation, ordinal)` (no hash, so no collisions), `UcGrantCommand`/`UcSeatSpec` v3.4, `retire_incarnation`, re-creation tests (§6.1). **4** no transition history: doors, lift holders and seats follow the registrar's latest state with history-free laws, lift legs are logged `UC_LIFT_GO` commands, walkers live only in their actor's session; skipped-read, delay, handoff and restore tests (§2.1, §6.1–6.4). **5** per-actor watermark retirement in id order, stopping at pending ids, one row per request, `UC_RETIRED` for holes, a stated retry guarantee, 384-row refusal, detach/reattach (§8.1). **6** fixed caps for actors, rows, leases, the seat catalog and the ring; incarnation reclamation; `bound_bytes` from caps; churn in the hour tests (§8.2–8.3, §11). **7** a walker-specific relocation: point velocity and support velocity carried, `angular` 0, facing re-projected, one checked increment for every frame change including `Place` and seats (§4.10, §5.2). **8** SeatPending until the incarnation, pose and relocation resolve, never bypassed; SeatHold for blocked exits (§6.4). **9** a 32-sample ring with `seq` and gaps, an observer reading it through delay channels, link history with velocity conversion at the older sample's tick, extrapolation and discontinuity rules; the F0 test through that path (§7.5–7.6). **10** every operand bounded (scales ≤ 1.0, speeds ≤ 100 m/s, ±2⁴⁰ saturation, lift and ladder operands), the dead-reckoning square < 2⁸⁸, sample velocity proved within `i32`, bound tests (§3.4, §10). **11** a BVH with linear memory replaces the grid; a refused carry stops the move; feature order, validity, ties and initial-overlap normals specified; an exact rational oracle with adversarial and N6 cases (§4.4–4.5). **12** extents kept in record order (crouch radius 0.37 m, wider than standing); both stance changes clearance-checked; a swept vertical adjustment with ceilings and overhangs (§3.1.2, §4.6–4.7). **13** the actor's stored `maxClimbAngle`; the ground step's order (probe, swept adjustment, support) and non-walkable, zero and tilted cases; multi-angle tests (§4.6, §4.8). **14** Unreal sends intents only: lift departures, ladder reach, lift path and seat-exit clearance are rules decisions; replay and presentation-independence tests (§6.1, §6.3–6.4, §11 PR 4). **15** a complete transition descriptor in `UcWalker`, with a sequence number, in every baseline (§6.6, §7.4). **16** door and lift state with their commands moved to PR 2 so its reachability test stands alone; PR 4 waits for F9's parts, with ownership of the keys stated; §12 gains a disposition column and §14 a test column covering every declared policy. Also renumbered after WP-F6 (kinds 7–8, commands 22–26, ABI v3.4, encoding 5, checkpoint v7, rules 5) |
| 2 | Terra (`out/review/f8-brief-terra2.md`) | 10 (4 P1, 6 P2) | Revised (r3). **1** no reconstruction is claimed: the latest registrar state applies when read; the guarantee is stated as replay exactness, a measured lag (p99 ≤ 1, max ≤ 6 ticks) and the listed consequences of a lag; tests compare a bound session with skipped and delayed reads against an unbound session fed the same system commands, and assert positions and modes (§6.1, §11). **2** flight control keyed by the pilot seat's incarnation (`ShipFlight`, kind 12), acquired, renewed, expired and released with it; the host's `UC_PILOT` read keyed; WP-F4's `pilot_floor` retired; re-creation tests with the pilot seat held (§6.1, §15). **3** transitions start only within `T_MAX` = 16 m per axis, seats resolve only within 4 m, ladder and seat offsets admitted ≤ 5 m; a per-tick bound table for every quantity the motor writes; boundary tests at `T_MAX` and `T_MAX + 1` (§3.4, §6.4, §6.6, §10.2). **4** the route walk-out is the Golem's (pilot seat → its own exit → the Lorville hangar), with a Golem reachability test and a PR 1 blocker report; the C2 stays for traversal automation (§5.3, §11). **5** overlap handled by a motion-independent overlap set: triangles intersected at a sweep's start are left out, so a walker is never stranded (it may pass through them, declared); tests with an intersecting axis and inside a door slab (§4.5). **6** support velocity is the support point's velocity carried into the walker's frame through the member's links, for every member; ground-stop riders on translating and yawing ships, exterior riders (§4.6). **7** the sample cursor is `(generation, seq u64)` with defined gap rules across re-creation, tested with a slow observer (§7.5–7.6). **8** `animationTravelDistance` in `[0.1, 100]` rungs and the metres per rung in `[10 µm, 2 m]`, the climb targets ≤ 100 m/s, zero and boundary tests; a divisor sweep lists every divisor's lower bound (§3.4, §10.2). **9** `bound_bytes` derived in code from the containers (B-tree node bound, reserved buffers, the channel) under tighter caps (1,024 actors, 128 rows each), and pinned by counting-allocator tests at the caps and through the hour test (§8.2–8.3). **10** the lift's queue, doors, gateway, departure and dwell, door sensors, ladder auto-mount and seat timing move into the rules; Unreal sends intents only (lift calls on the button press, use-key seat claims and releases); the independence test runs scripted tick-stamped intents through the live path at 60 and 30 fps, with presentation collision and checks disabled and clips slowed, comparing state hashes (§6.1–6.5, §9.3–9.4, §11 PR 4). Sweeps: every ship resource incarnation-keyed (published records carry the generation); velocities and support data stated in their frames; per-tick bounds tabled; divisors bounded; Unreal decisions removed (sensors, lift state machine, auto-mount, seat timing, fall recovery, spawn positions) |
| 3 | Astra (`out/review/f8-brief-astra3.md`) | 21 (9 P1, 12 P2) | Revised (r4). **1** a call for the current stop while Idle opens the doors; the game retains a press until its grant is published and sends it once; cold-start test through walking in (§6.3, §9.3). **2** WP-P5's ground contact kept in the rules: the carriage box cast against the parent's geometry at a downward departure, `to_offset` and `at_offset` stored, the return planned from the contact; tests on the landed C2 (§6.3). **3** environment `interior` grids from F3's extractor; `environment_frames` gives `c2_hangar`'s hangar its grid; asserted on the prepared bundle (§3.2, §3.4). **4** planar features tested on both sides, with the in-plane hexagon when the axis lies in the triangle's plane; the oracle brackets the minimum first; a pinned wall-interior hit (§4.5). **5** a ship skipped only by its full contact reach (both aperture endpoints, carriage travel); BVHs with both aperture endpoints and per-carriage translated trees; the complete contact query against brute force on the open ramp and at the ground stop (§4.4–4.5). **6** ladder dismounts composed with the climbing pose, the foot variant by the loop's phase, the six top clips extracted and published as `variant`, both C2 variants tested on the top deck (§6.5). **7** a commands-by-mode table: F1's thrust, reframe and test seat refused for walkers, `Place` refused under a seat grant; tested bound, unbound and after restore (§2.3). **8** live incarnations registered at placement; retirement a flag on each row that never fails, so `Destroy` never depends on registrar capacity; retired rows accept only release and expiry; capacity and late-renewal tests (§6.1, §8). **9** old calls and records unchanged; strided keyed calls and records added (`uc_registrar_ship_seats`, `uc_grant_submit_keyed`, `uc_grant_read_keyed`); a compiled v3.3 caller test (§6.1). **10** `remount` and `transition_seq` kept in state, expired input cleared, restore invariants per lift phase and for ladder braking; restore declared offline only; mid-state round trips (§2.2, §2.4). **11** every ladder field the runtime reads (`autoMountable`, `radiusOffset`, remount delays, angles ≤ 0 disabled), the zero-speed climb loop stored as its rise, climb interval and mount heights admitted, the nearest eligible ladder (§3.2–3.4, §6.5). **12** the skin backed off along the normal's projection with a stated clearance; one probe interval per tick; a step committed only with support at the committed feet, an obstructed step-up undone; tests for grazing, fast falls and low ceilings (§4.5–4.6). **13** entry and exit both tested on the ship's capsule at the same feet point; composition with F5's crossings stated; rolled-ship tests (§5.2). **14** aperture and lift rows reserved at ship `Create`, so autonomous changes never lack one; publication and checkpoint maxima from the reserve (§2.4). **15** `Δ`-based application lag (one tick without skips), superseded revisions counted, system commands ingested from the corpus through the system path; zero skips asserted, not zero lag (§6.1, §11). **16** samples carry a registrar stream, the registrar tick and frames by identity; the cursor is `(stream, generation, seq)`; fresh-session and creation-order tests (§7.5–7.6). **17** a sample on every support snap and the pre-step sample, so a step lies in one Hermite segment; scored at every display tick (§7.5, §11). **18** a prepared start: `player.start_ref` resolved at prep by `scenario-start` into `player_start`; cold start on both scenarios without an Unreal query (§9.2). **19** door access uses registry facts and canonical membership; an occupied doorway defers the close in the rules; boundary amended; policy test through the real path (§6.1–6.2, §11). **20** the metric defined as requested bytes, retained and peak (scratch included), derived from the containers, measured by allocator tests including simultaneous expiry at full occupancy; no allocator ceiling claimed (§8.2). **21** `UC_CAP_WALK` in PR 2 and `UC_CAP_WALK_GRANTS` in PR 3, final layouts reserved in PR 2, tests in the PR that promises (§7, §11). Sweeps: autonomous changes (sensors, lift phases, crossings, ground contact) checked against the reserve and restore; state needed after restore stored; no existing array or call changed; replay outcomes independent of registrar capacity and Unreal observations; proofs in one frame (membership on the ship's capsule, dead reckoning within a frame). No scope moved to a follow-up package |
| 4 | Astra (`out/review/f8-brief-astra4.md`) | 20 (7 P1, 13 P2) | Revised (r5), **reducing surface**: Phase 1 is one session (§2.1); multi-session scope moved to the Phase 2 follow-up "walking across sessions" (§16): shared incarnations and registrar identity, door and lift sharing, cross-session streams and clocks, concurrent catalog scratch. Removed with it: registrar keys, catalogs and keyed calls of F8's own (seats and flight control use F9's, WP-F1 §6), `UC_APERTURE` and `UC_LIFT_HOLDER` (doors and lifts are session commands, `UC_DOOR` and `UC_LIFT_CALL`), the lag metric and clock offset, sample streams and frame identities, tagged receipts, the waypoint start; commands are now 22–25. **1** no lift grant under the driver; one open operation for a current-stop call and an arrival; cold-start test (§6.3, §9.3). **2** the step limit on the probe's actual contact point, contact groups walkable independently of triangle order; tests from both orders and four offsets (§4.6). **3** every sample trigger evaluated each tick, the pre-step sample even when a scheduled send is due; the sprint reversal pinned at the three send phases (§7.5, §11). **4** mapped doors leave the registrar under the driver: no post-grant correction, cargo relock as explicit `UC_DOOR` intents, the rules defer closes; command-log comparison with a failed clip and a cargo cycle (§6.2, §9.3, §11). **5** removed to Phase 2 (§16). **6** removed with the clock offset (§6.1, §16). **7** per-axis `i128` rejection before every squared distance; extreme-position test (§4.4, §10.2). **8** system commands emit the ordinary command event, one per entity per tick, so F6's bound of 196,992 holds unchanged; its derivation text amended; watermark test (§6.1). **9** cylinders and spheres by closest approach with exact 256-bit decisions in a 10⁻⁶ mm band; the long grazing miss and hit pinned (§4.5). **10** doors settled from tick 0; a close checked for occupancy when decided, at stage 1 and stage 6 (§6.2). **11** a committed destination from Closing, zero-travel arrival, settling of zero-duration phases within the tick, restore rules per phase (§6.3). **12** the runtime's order adopted (dismount tried at the advanced height, then the ceiling); only the left-foot right exit is reachable on the C2, both compositions on fixtures (§6.5). **13** single session: frame ids are never reused, `seq` continues across walker generations (§7.5). **14** `UC_CLAIM`/`UC_RELEASE` keep `trusted_ok`; no tagged results (§2.3). **15** support cleared at every relocation and re-probed at `f₀` on a rollback (§4.6, §5.2). **16** the prepared start moves to PR 2 with the probe, a seat's exit end only, millimetre-quantised and clearance-checked; mode restore tests in the PR that adds the mode (§9.2, §11). **17** catalog batches capped at 256 before allocation; one operation at a time; hour-run cap assertions and post-reclamation baselines (§8.2, §11). **18** a wire grammar with presence tags fixed by the mode, the stance mapping, `u64` counters with checked exhaustion, golden bytes at the last values (§2.2). **19** a pilot's demand acts only while its walker is Seated in a pilot seat (amends WP-F4 §3) (§6.4). **20** `airControl` and `airResistance` admitted only at 0, `groundContactEps` carried unused, spherical environment grids refused (§3.1–3.2, §14) |
