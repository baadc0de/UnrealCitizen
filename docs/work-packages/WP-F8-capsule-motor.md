# WP-F8 — The Rust capsule motor: walking aboard in the canonical core

Phase 1, wave 2 (`docs/work-packages/WP-F0-phase1-plan.md`, row F8). Phase 0's Walking gate (WP-N4,
`viewer/verification/WP-N4.md`) passed its §6 criteria and failed the full brief: moving the whole exterior every frame
costs +20–22 % p99 frame time in outward views over terrain, and collidable exterior content cannot move with the
universe root (about 4.7 µs per body). That verdict selects the frame-local Rust capsule motor (`docs/04-persistent-universe.md`
§2.2). N4 also found that a linear 20 Hz observer misplaces a walker by 53 mm at the ladder's exit clip, and that samples
carrying velocity with Hermite interpolation keep it at 33 mm: walking samples carry velocity.

F8 lands:
- the **walker**: an entity kind whose capsule, speeds and traversal come from the game's data, moved by a motor in
  `crates/uc-rules/src/walk/` in exact integer arithmetic on F4's motion lattice, in the frame of the ship, hangar or
  body it stands in;
- **frame membership** for walkers: ship ↔ hangar by the ship's physics-grid volume, with gravity from F5's
  environment sample and a ship's own grid;
- **traversal** in the rules: doors (pack apertures), the C2's lift, seats and ladders, driven by the registrar's
  fenced grants as trusted transitions, the same pattern as WP-F4's `UC_PILOT`;
- **walking samples** with velocity, at a re-set rate, to a bounded per-actor board in the registrar, and the
  registrar's retention bounded;
- **Unreal**: first person presents the canonical walker; CharacterMovement no longer moves the player in the game.

**Acceptance (F0, row F8).** "Lift, ladder, door and seat automation green; ship → hangar frame switch with zero
stale-epoch applications; observer within 50 mm; registrar memory bounded over an hour." §11 turns each into a
measured check. F8 needs F1 (merged); its Unreal PR also needs F9's bundle loading and ship identity (§9.1).

**Sources.**
- The code at `b3f1d64` (§1). WP-N4, WP-N5 and WP-N6 verification records; WP-P5 (lifts), WP-P6 (seats, ladders),
  WP-F1, WP-F4, WP-F5 briefs.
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
**Declared**: F8 chose it; §14 gives the trigger and the consequence, §12 the register row.

## Deliverables, in order

1. **PR 1 — data.** Two new section kinds: `actor` (the player's stances, speeds, inertia, slopes, jump) and
   `interior` (a ship's grid gravity, door timings, lifts, ladders and seat exits), their writers, the prep step,
   `scenario-verify`, the requirements, and the archive test over the Player, the C2, the Golem and the Gladius (§3).
2. **PR 2 — the motor.** The walker kind, its canonical state and encoding; input; the motion law; contact against
   the simulation pack (broad and narrow phase); ground, steps, slopes, jump, stances; gravity in ship frames;
   membership crossings; ABI v3.3 for walkers; the corpus; determinism; cost (§2, §4, §5, §7.1–7.4, §10).
3. **PR 3 — traversal and the registrar.** Trusted transitions for doors, lifts and seats; ladder actions; the
   canonical resource ids; walking samples and the registrar's board; bounded retention; the Rust observer
   (§6, §7.5–7.6, §8).
4. **PR 4 — Unreal.** The walker driver behind an SCBridge extension point, first-person presentation, lifts, ladders,
   seats and doors under the driver, the grant subsystem, the automation, the frame-switch, observer and one-hour
   runs, and `viewer/verification/WP-F8.md` (§9, §11).

Each PR updates the documents whose contract it changes (§15) and the register rows it brings in (§12).

## 1. What exists (from the code)

- **Bodies are points.** `Kind::Body` (`registry.rs`) is "a point entity for walkers and props until F8" (WP-F1 §1).
  `Rules::step` (`lib.rs`) moves every entity by its velocity; only ships get a model step and contact. Bodies get
  F5's environment sample at stage 2 and ignore it (WP-F5 §3.1).
- **The capsule.** `contact.rs` has `Shape::Capsule { radius, half_segment }` (upright along the local +Z), a swept
  capsule found by two 56-step bisections in `f64` (`capsule`), `walk()` (sweep the `Deck` layer, and `Hull` only when
  the start's axis is outside the vehicle's `Grid` volume), and `in_grid` (closed-volume membership of an upright
  segment). The contact gate (WP-N6) uses them; nothing in a tick does. Each sweep scans every object and triangle
  with an AABB cull: the C2 pack has 60,381 triangles.
- **Ship contact.** `hull.rs` (WP-F4 PR 2) resolves a ship's hull box against its content frame's environment, with
  apertures at their pack's initial state, without a broad phase ("A broad phase within an environment is F7's",
  WP-F4 §6; F7 has not landed).
- **Gravity.** F5's walk (`World::walk`) considers content frames only. A ship frame has no grid rule, so an entity
  inside a ship takes its parent's gravity, rotated in: in deep space, zero.
- **Seats in the rules.** The ship's test seat (`Op::Claim`, `Op::Release`) is F1's arbitration fixture; the real
  seat authority is the registrar (WP-N5).
- **The registrar** (`ucsim/src/registrar.rs`, `uc-rules/src/grants.rs`) keeps every admission (`State::admitted`)
  and every terminal (`Grants::outcomes`) for its lifetime, so a retry of any request returns its original outcome.
  Walking samples are registrar requests (`Resource::Pose`, `Action::Use(x_mm)`): one admission and one terminal each,
  at 20 Hz (`uc.Grants.PoseEveryTicks` 3). The N1 gate run held 6,376–7,237 requests; one hour of walking adds 72,000
  per actor. The registrar's `Pose` is `{seat, frame, epoch, x_mm}`; the pose epoch starts at 1 and advances on seat
  entry, exit and expiry.
- **Trusted input.** A bound session refuses `UC_PILOT` from callers; the host submits the registrar's FlightControl
  transitions itself as system commands (source sequence and request zero, no lane, no receipt), applied only when
  their epoch advances (WP-F4 §3, `host.rs:268-301`).
- **Session lanes** keep one high-water mark per lane (`host.rs:43-49`, `admission_code`): bounded per lane.
- **Unreal.** `ASCFirstPersonCharacter` walks with CharacterMovement and literal "viewer defaults" (radius 34 cm,
  half-height 88 cm, step 45 cm, eye 64 cm above the capsule centre, `SCFirstPersonCharacter.h:30-47`); acceleration,
  braking, friction, jump, gravity and walkable slope are engine defaults; walk and run speeds come from the body's
  blend space. The C2 lift carries the player through CMC's movement base (`SCVehicleLifts.cpp:491-527`); ladders and
  seats set `MOVE_None`, move the actor from clip root motion and hand back with `MOVE_Walking`
  (`SCLadderRuntime.cpp:158-222`, `SCSeatRuntime.cpp:486-696`). Doors block through skinned collision. The walking
  sample sent to the registrar is the frame-local X in mm (`UCGrantSubsystem.cpp:936-967`). The N4 fixture's
  `FPoseSample`, `FObserver` (Hermite, generations) and `FFrameTracker` are test code (`WalkSpike/UCWalkSpikeModel.h`).
- **The game's session is the toy session** (`UCSimSubsystem.cpp:106`): no pack, no ship identity. F9 loads the
  scenario bundle and gives placed ships their identity by `Create` (WP-F0 row F9).
- **The pack** (`docs/pu/simulation-pack.md`) has the contact layers (`Hull`, `Deck`, `Grid`), apertures with open and
  closed triangles, and `Seat`, `Pad` and moving `Frame` poses. It has no lift, ladder, seat exit, door timing, ship
  grid gravity or player parameter. The C2's lift carriage is static `Deck` geometry at the hold (WP-P5 §4).

## 2. The walker in the canonical state

### 2.1 Kind and identity

- **`Kind::Walker` = 3**, a third entity kind (ship 1, body 2). A walker's `content` is the ordinal of its `actor`
  section among the bundle's actor sections (zero-based; one on the route).
- A walker's persistent id is its actor's id (`UcConfig.actor` in a bound session): one walker per actor, created by
  `UC_CREATE` under that requested id (§7.1).
- Body entities keep F1's point behaviour. The ship's test seat stays F1's fixture; a walker is not a test-seat holder
  (`seat()` denies it, as it denies a ship).

### 2.2 The walker part

Present exactly when `kind` is `Walker`. The entity's own fields keep their meaning: `frame`, `membership`, `pos`
(the **feet**: the point on the capsule's axis at ground level, s-units), `vel` (v-units, frame-relative, the
support's velocity included), `orientation` (the facing as a yaw quaternion about the frame's +Z, F4's canonical
`Quat`), `angular` (always zero).

| Field | Type | Meaning |
|---|---|---|
| `mode` | `u32` | 0 Walking, 1 Ladder, 2 Transition, 3 Seated |
| `stance` | `u32` | 0 Stand, 1 Crouch (index into the actor section's stance rows, §3.1) |
| `facing` | `u32` | yaw in µdeg, `[0, 360,000,000)`, measured from the frame's +X toward +Y; `orientation` is derived from it (F8-3) |
| `grounded` | `u32` | 0 airborne, 1 grounded |
| `support` | `(u64, u32, u32)` | when grounded: the support's owner (the ship's persistent id, or zero for a content frame's environment), object and triangle (§4.6); zeros otherwise |
| `support_vel` | `[i64; 3]` | when grounded: the support's velocity this tick, v-units (a lift carriage's, §6.3; zero otherwise) |
| `pose_epoch` | `u64` | the registrar's pose epoch for this actor, from `UC_SEATING` (§6.4); 1 at creation |
| `input` | latched `UC_WALK` or none | the move, gait, facing, crouch and action of the last applied `UC_WALK`, its `(frame, membership, pose_epoch)` and its expiry tick (§7.2) |
| `jump_seq` | `u32` | the last applied jump sequence (§4.3) |
| `discontinuity` | `u32` | incremented by a `Place` and by a refused transition start (§4.10, §6.4); observers never interpolate across it |
| `ladder` | `(u32 ladder, i64 h, i64 rate)` | in Ladder mode: the ladder's ordinal in the interior section of the ship whose frame the walker is in (§6.5), the height along its axis (s-units) and its rate (v-units) |
| `transition` | see §6.6 | in Transition mode: start and end pose, start tick, duration, the mode that follows |
| `seat` | `(u64 ship, u32 generation, u32 pose)` | in Seated mode (and while entering a seat): the ship incarnation and the vehicle section's `Seat` pose ordinal |

All fields are canonical state, hashed and checkpointed (§2.4).

### 2.3 Frames

A walker lives in one frame, like every entity: a ship frame (aboard), a content frame (a hangar, a station, a city or a
body frame), or the root. Its position, velocity and facing are in that frame. Frames carry their children with no
inertial terms (WP-F4 §2, WP-F5 §2.3), which is what walking aboard requires: a walker in a ship frame is unaffected by
the ship's acceleration and rotation. It changes frame only by:
- the membership crossings of §5.2 (ship ↔ its parent frame);
- F5's body-grid crossings (WP-F5 §2.5), unchanged;
- a seat transition into its ship's frame (§6.4), and a `Place` (§4.10).

### 2.4 Encoding and restore

- **Registry encoding version 4** (3 was WP-F3's), checkpoint v6 (magic `UCN1CP06`). A walker row is the common entity
  fields, then the walker part in the order of §2.2; a ship row gains its aperture and lift states (§6.2, §6.3),
  **sparse**: a `u32` count, then only the apertures whose state differs from the pack's initial one and the lifts not
  at rest at their rest stop or with a nonzero epoch, in ordinal order. The golden test
  (`canonical_encoding_golden_bytes`) gets a walker, a ship with two apertures and a lift, written from this
  specification.
- **Session limits** (new rows of `limits`): at most 65,536 non-initial aperture states and 4,096 non-rest lift states
  in a session. A transition that would exceed one is a no-op, counted in the status (Declared; the route uses about
  50 and 2).
- **Restore validates**: the mode and stance codes; `facing < 360,000,000` and `orientation` equal to its yaw
  quaternion (F8-3); `angular` zero; a support only when grounded; a latched input's fields within §7.2's ranges; a
  ladder that exists in the walker's ship; a transition whose duration is 1 to 2¹⁶ ticks and whose poses are admitted;
  a seat whose ship is live at that generation with that `Seat` pose; aperture and lift states within §6's ranges.
- The checkpoint ceiling (`UC_CHECKPOINT_MAX_BYTES`) is recomputed with the walker part on every live entity and the
  two state limits above, and published.

## 3. Data (PR 1): the `actor` and `interior` sections

Two new kinds, each schema 1, in the pack's wire contract (`docs/pu/simulation-pack.md`). Every value is a DataCore
field or the decomposed package's, converted once (F8-1); the writer never branches on an asset name and finds roles by
component or record type.

### 3.1 `actor` (kind 6): the player

Section id: the entity class name as given to the writer (`Player`). At most one per bundle on the route; a walker's
content is its ordinal.

| Field | Source (LIVE 4.10.2) | Player value (record order) | Unit stored |
|---|---|---|---|
| stance rows (Stand, Crouch, Ladder, Seated) | `SActorComponentParams.stancesDataRecord` → `ActorStanceConfig.ActorStanceConfig` (`49bb7208-…`), `stanceDimensions[]` in list order, the first row whose filters match (§3.1.1) | Stand: `Stand_NoWeapon` (`e18854d2-…`); Crouch: `Crouch` (`c1d8b755-…`); Ladder: `Ladder` (`60112033-…`); Seated: `Seated` (`b90b070f-…`) | — |
| per stance: `size` (x, y, z), `heightCollider`, `pivot`, `viewOffset`, `groundContactEps`, `groundTraceSpreadSizes`, `capsuleAxis` | `ActorStanceDimensions` (layout `StarCitizen.exe 4.10.201.48085 sub_142f32530`) | Stand: (0.36, 0.36, 0.15), 1.1, (0, 0, 0), (0, 0.15, 1.69), 0.01, (0.25, 0.25), (0, 0, 1). Crouch: (0.37, 0.41, 0.05), 0.77, (0.1, 0.15, 0), (0, 0.35, 1.0), 0.01, (0.25, 0.25), (0, 0, 1). Ladder: (0.39, 0.41, 0.15), 1.05, (0.1, 0, 0). Seated: (0.33, 0.33, 0.15), 1.2, (0, 0, −0.75) | µm; vectors in the pack basis (record `(x, y, z)` → `(y, x, z)`, F2's convention) |
| per stance: the speeds `walkSlowSpeed`, `walkMidSpeed`, `walkFastSpeed`, `runSlowSpeed`, `runFastSpeed`, `sprintSpeed`, `defaultSpeed` | `stanceSpeeds[]`, the first matching row (layout `sub_142f32870`) | Stand: `Stand_NoWeapon` (`754c284f-…`): 0.9, 1.4, 2.25, 3.4, 5.58, 7.2, 3.4 m/s. Crouch: `Crouch` (`242e7494-…`): 0.9, 2.1, 2.3, 0, 2.3, 0, 2.3 | µm/s |
| per stance: direction scales `strafeSpeedScale`, `strafeForwardSpeedScale`, `backwardSpeedScale` | `SActorComponentParams.movementModifiersRecord` → `ActorMovementModifiers.PlayerMovementModifiers` (`ebb58d66-…`), `baseModifiers.standing` / `.crouched` | standing 0.75, 0.75, 0.75; crouched 0.7, 1.0, 0.7 | ppm |
| `inertia`, `inertiaAccel` | `Player`'s `SEntityActorPhysicsControllerParams` (`physType`); copied to the physics engine's inertia slots by `sub_145b7d3b0` | 50, 50 (per second) | ppm of 1/s |
| `airControl`, `airResistance` | same; `sub_145b7d3b0` | 0, 0 | ppm |
| `maxClimbAngle`, `minFallAngle`, `minSlideAngle` | same; `sub_145b7d3b0` | 50°, 50°, 75° | µdeg |
| `Mass`, `maxVelGround`, `timeImpulseRecover` | same | 110 kg, 32 m/s, 1 s | carried, unused (§14) |
| `jumpHeight`, `useJump` | `SActorComponentParams.jumpFallLandParams` → `JumpFallLandParams.ActorJumpFallLandPlayerParams` (`99e2b0d4-…`) | 0.5 m, true | µm, flag |
| default gait | `LocalPlayerSpeedThrottleComponent.PlayerSpeedThrottle` (`f2cdffc4-…`) `params.defaultSpeed` | `FastRun` | gait code (§4.2) |

#### 3.1.1 Stance selection

The stance config lists rows with state filters (`filterBy…`, `Any` meaning unconstrained); the client takes the first
row whose filters match the actor's state (list order is specific-first: `Stand_NoWeapon` at 12 precedes `Stand` at
18). The writer evaluates the filters for four fixed walker states and stores the selected row's GUID with each
stance: Stand = `{StanceState Stand, PoseState NoWeapon}`, Crouch = `{StanceState Crouch, PoseState NoWeapon}`, Ladder
= `{State Ladder}`, Seated = `{StanceState Seated}`; every other filter `Any`, `CharacterType` the player. A state that
matches no row, or a filter field the writer does not know, is an extraction error naming the row. **The walker is
unarmed** (Declared, §13 Q2): F8 has no weapon state, so a drawn weapon does not change the capsule (the `Stand`
row would widen it to 0.39 m).

#### 3.1.2 Reading the stance dimensions (Declared)

The field names are CryEngine's `pe_player_dimensions` (`sizeCollider`, `heightCollider`, `groundContactEps`;
reflection `sub_145b86550`), and `sub_145a0aa40` copies the stance's `size`, `heightCollider`, `pivot`,
`groundContactEps`, both spread sizes, `capsuleAxis` and a constant capsule flag into the physics dimensions. F8 reads
them with CryEngine's meaning:
- the collider is a **capsule** with radius `size.x`, half-segment `size.z`, its centre `heightCollider` above the feet
  along `capsuleAxis`;
- below the capsule is a **leg gap** `g = heightCollider − size.z − size.x` that only the ground probe sees (§4.6):
  Stand 1,100,000 − 150,000 − 360,000 = **590,000 µm**, Crouch 770,000 − 50,000 − 370,000 = **350,000 µm**;
- `size.y` is carried and unused (it equals `size.x` for Stand; Crouch's 0.41 is ignored);
- `pivot` is carried and unused: its meaning (a horizontal collider offset?) is not established, and Stand's is zero;
- `viewOffset.z` is the eye height above the feet (presentation only, §9.2).

The client's per-frame use of these was not traced; §14 lists what follows if the reading is wrong.

### 3.2 `interior` (kind 7): a ship's walkable interior

Section id: the vehicle's, beside its `vehicle` and `flight` sections; the writer emits one for every vehicle (empty
lists where a ship has none). Object, aperture and pose references are ordinals into the **same id's `vehicle`
section**, checked at decode.

| Part | Fields | Source |
|---|---|---|
| grid | gravity (µm/s², pack basis), `inherit` flag | `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`: `gravity`, `inheritGravity`; read by the client's grid code, `sub_142785270`, `sub_142987550`). C2 (0, 0, −9.81) m/s², not inheriting |
| apertures | per aperture of the vehicle section: `open_ticks`, `close_ticks` | the decomposed package's clip that bakes that aperture's open and closed endpoints: its key count at the clip's frame rate, divided by `SCItemDoorParams.DoorAnimationSpeed` (instance override, else class), in ticks rounded up (F8-1). An aperture without a clip duration: 0 (it flips at once) |
| lifts | per entity whose class has `SCItemElevatorParams`: its entity id; `MaxSpeed`, `EasingDistance` (µm/s, µm); the carriage's objects (vehicle-section object ordinals whose source placement is the carriage or one of its riders, by `parent_entity_id`); the stops in chain order (positions in the pack basis, µm) and the rest stop's index | WP-P5 §4's `interiors[].lifts[]` (`stops[]` from the path-node chain, `riders[]`, `rest_node_id`). C2 `CRUS_Hercules_Lift_Platform` (`ea08b529-…`): 3.5 m/s, 5.1 m, three stops at container z −14.65, −7.875 (rest), −0.5 |
| ladders | per ladder placement: its entity id, its transform (origin at the bottom, axis up, facing), `height`, `playerHorizontalOffset`, `mountClimbDistanceFromBottom`, `stopClimbDistanceFromBottom`, `stopClimbDistanceFromTop{Back,Left,Right}`, `movementSpeedUpwards`, `movementSpeedDownwards`, `movementSprintUpSpeedScale`, `movementSprintDownSpeedScale`, `movementAcceleration`, `movementInertiaDecayRate` (rungs per second and per second², as the runtime reads them), the auto-mount radii (walk, run) and `approachAngle`/`facingAngle` at each end, the top exits (back, left, right), `userIgnoreStaticCollisions`, `animationTravelDistance`; per traversal clip (`mount_bottom`, `mount_top`, `climb`, `dismount_bottom`, `dismount_top`): its root displacement (µm, ladder frame) and duration (ticks) | the placement's `ladder.definition` and `ladder.motion` as `SCLadderRecords.cpp` reads them (Read), the clips as the ladder runtime selects them |
| seats | per `Seat` pose of the vehicle section: the enter and exit clip durations (ticks) and the exit end (the seat attachment composed with the exit clip's root displacement, µm and quaternion in the pack basis) | the seat access records and clips as `SCSeatRuntime` selects them (`exitState`, the `Exit` fragment for the entrance's side; WP-P6) (Read) |

### 3.3 Conversion

F8-1: a DataCore `f32` is converted from its exact value, half away from zero, once, at write time: metres → µm,
m/s → µm/s, per-second rates and scales → ppm, degrees → µdeg. Clip durations: `⌈keys ÷ fps ÷ speed × 60⌉` ticks in
exact rational arithmetic. The section stores the converted integers and, for each, the record path it came from (as
F3's `Interpreted` values do), so the archive test can reproduce them.

### 3.4 Requirements and admission

- **Requirements.** A ship requires `(interior, 1)` besides its model's pairs; a walker requires `(actor, 1)`
  (`Requirements` gains a walker list; WP-F0 "Required sections"). Checked at session creation and at `Create`.
  Bundles prepared before PR 1 are refused (`UC_INCOMPATIBLE`) and re-prepared.
- **Admission** (session creation; refusal names the section and field):
  - speeds, rates and accelerations ≤ 2⁴⁰ of their stored unit, ≥ 0; scales ≤ 10⁷ ppm; angles in `[0, 90°]`;
  - stance radius and half-segment in `(0, 2⁻¹ m]`, `heightCollider` > radius + half-segment, the leg gap ≤ 2 m,
    `capsuleAxis` exactly (0, 0, 1) for Stand, Crouch and Ladder (prone and others are not used);
  - grid gravity ≤ 2³⁰ µm/s² per component (F5's bound);
  - apertures: `open_ticks`, `close_ticks` ≤ 2¹⁶; at most 1,024 apertures per vehicle (the C2 has 46);
  - lifts: at most 64 per vehicle, at most 64 stops each; ≥ 2 stops, strictly monotone along exactly one pack axis (the other two
    coordinates equal; Declared: no bends); `MaxSpeed`, `EasingDistance` > 0; the carriage's object ordinals valid and
    disjoint from other lifts';
  - ladders: at most 64 per vehicle; height > 0, speeds > 0, stop distances within the height, clip durations 1 to
    2¹⁶;
  - seats: clip durations 1 to 2¹⁶, exit end within ±2³¹ mm.

### 3.5 Writer, prep and archive test

- `scviewer sim-pack <vehicle>` writes `vehicle`, `flight` and `interior`; `scviewer actor-pack <class> <out>` (new)
  writes the `actor` section. Prep (`SCPrepareCommandlet.cpp`, the simulation-pack step) adds the actor pack to every
  scenario's packs and to the bundle's inputs (after the vehicle packs); `scenario-verify` checks that each vehicle pack
  holds `vehicle`, `flight` and `interior` and that the bundle has exactly one `actor` section.
- `crates/scviewer-core/src/actor_data.rs` and `interior_data.rs` (new) extract; `crates/uc-pack/src/actor.rs` and
  `interior.rs` (new) hold the codecs with `Section::validate`.
- **Archive test** (`cargo test -p scviewer-core --test actor_interior -- --ignored`, at prep like F2's): every value of
  §3.1 for `Player` (the selected row GUIDs included), the C2's grid, lift, ladder (the 7.25 m instance, right-only top
  exit, WP-P6) and seats, the Golem's and the Gladius's interiors, each against the record field read independently by
  `scviewer record`; every aperture duration against the package clip it came from.

## 4. The motion law (PR 2)

`crates/uc-rules/src/walk/` (replacing the empty `walk.rs`): `mod.rs` (the step), `input.rs`, `ground.rs`,
`sweep.rs` (broad and narrow phase), `traverse.rs` (PR 3).

### 4.1 Where the walker steps in the tick

WP-F4 §1's order, with walkers last in stages 3–5:
1. **Commands** (stage 1): `UC_WALK` latches input; trusted transitions apply (§6); `Place` (§4.10).
2. **Environment** (stage 2): F5's sample for every entity from the stage-1 snapshot, walkers included (§5.1).
3. **Ships and bodies** step (stages 3–5) in persistent-id order, as today.
4. **Walkers** step (stages 3–5) in persistent-id order, **after every other entity**: each reads ships' end-of-tick
   poses, lift carriage offsets and aperture collision states for tick `k`, and only its own walker state. No walker
   reads another walker (walkers do not collide with each other, §16), so the walkers' order does not change outcomes.
   (Declared: a walker sees a ship that moves this tick at its end pose.)
5. **Crossings** (stage 6): F5's body crossings for every entity, then the walker membership crossings of §5.2.

`Rules::step` dispatches on the kind; a walker's stage 3 is the motor below, which moves the position itself (the
generic `position::advance` is not applied to walkers).

### 4.2 Input to desired velocity

A latched input is **live** at tick `k` when it has not expired and its `pose_epoch` equals the walker's (§7.2);
otherwise the move is zero, no jump or action is taken, and the stance stays as it is. A live input's move, gait,
crouch and jump are relative to the walker's facing and body, so they stay live across a membership change (the
relocation carries the facing). Its **facing** is absolute in the frame it named, so it applies only while the
latched `(frame, membership)` also equal the walker's; after a crossing the walker keeps its carried facing until an
input of the new membership arrives (Walking mode only).

- **Gait** codes: 0 WalkSlow, 1 WalkMid, 2 WalkFast, 3 RunSlow, 4 RunFast, 5 Sprint (`params.defaultSpeed`
  `FastRun` = 4). The gait's speed is the stance's field (§3.1). A zero speed (Crouch's `runSlowSpeed` and
  `sprintSpeed`) falls back to the nearest lower gait with a nonzero speed, else `defaultSpeed` (Declared).
- **Direction** `m = (f, r)`, forward and right, ppm in `[−10⁶, 10⁶]` each. If `f² + r² > 10¹²` it is scaled to unit
  length: `m ← ⌊m · 10⁶ ÷ ⌈√(f² + r²)⌉⌋` (integer square root, F8-4).
- **Direction scale** (Declared selection over Sourced scales): `f > 0, r = 0`: 10⁶; `f > 0, r ≠ 0`:
  `strafeForwardSpeedScale`; `f = 0, r ≠ 0`: `strafeSpeedScale`; `f < 0`: `backwardSpeedScale`; `m = 0`: none.
- **Facing vectors**: `F = (cos ψ, sin ψ, 0)`, `R = (−sin ψ, cos ψ, 0)` in ppm, from `facing` by `libm` once per facing
  change (F8-3). In the pack basis +X is forward and +Y right, so a positive yaw turns right.
- **Desired velocity**, frame axes, v-units: `v_des = (s · c ÷ 10⁶) · (f F + r R) ÷ 10¹²` per axis, `s` the gait speed
  in v-units, `c` the scale (F8-4, truncated). Its vertical component is zero.

### 4.3 Velocity, gravity and jump

Let `g` be the walker's gravity (µm/s², frame axes, §5.1) and `v_sup` the support's velocity (§4.6).

- **Grounded.** The velocity relative to the support, `u = vel − v_sup`, approaches `v_des` horizontally; its frame-Z
  component is set to zero:
  `u_xy ← u_xy + ⌊(v_des − u_xy) · k ÷ (60 · 10⁶)⌉` per axis (F8-5), with `k = inertiaAccel` (ppm of 1/s) when
  `|v_des|² ≥ |u_xy|²`, else `inertia`, and `k` capped at 60 · 10⁶ (one tick reaches the target). At 50/s a tick closes
  5/6 of the gap: the Player reaches 99 % of a new speed in three ticks (50 ms), and the target exactly (a gap of one
  v-unit rounds to one for any `k ≥ 30/s`; a smaller rate would stop short by up to `6 · 10⁷ ÷ (2k)` v-units, which
  admission allows and the corpus covers). **The law is Declared** (CryEngine's
  living-entity reading of the two fields; the client's step was not traced); the rates are Sourced.
  Gravity does not act on a grounded walker.
- **Jump.** When a live input's `jump_seq` differs from the walker's (§7.2), the walker is grounded, `useJump` is set
  and the stance is Stand or Crouch: `u_z ← v_j`, `grounded ← 0`, and `jump_seq` is taken. `v_j = 60 · ⌊√(2 · |g_z| ·
  jumpHeight)⌋` v-units (µm/s² · µm, `u128` integer square root, F8-6), the speed that reaches `jumpHeight` under the
  frame-Z gravity in continuous time (Declared law, Sourced height). A jump request while airborne is taken and
  ignored. With `g_z = 0` no jump happens.
- **Airborne.** `vel ← vel + g` (exact: µm/s² are v-units per tick), the input does not act (`airControl` 0,
  Sourced), no drag (`airResistance` 0).
- Then `vel ← u + v_sup` when grounded. The tick's intended displacement is `d = vel` (s-units, exact).

**Witness.** On a flat floor under −9.81 m/s²: `v_j` = 187,925,460 v-units (3,132,091 µm/s); the jump tick and the
next 19 ticks rise by `Σ_{i=0}^{19}(v_j − i · 9,810,000)` = 1,894,609,200 s-units (**526.280 mm**, the integrator's
apex, 26.3 mm above the continuous 0.5 m; F4's velocity-first order).

### 4.4 The capsule and its contact set

The walker's capsule for its stance: axis along the frame's +Z, radius `r`, half-segment `h`, centre `feet + hc`. The
**contact set** of a walker in frame `W` at tick `k` (each member a pack, its layers and its link to `W`):
1. `W`'s own geometry: a ship frame's vehicle section, with that ship's aperture states and lift offsets (§6), layers
   `Deck`, and `Hull` only when the capsule's axis segment is outside the ship's `Grid` volume at the tick's start
   (`contact::walk`'s rule); a content frame's environment section, `Deck` and `Hull`, apertures at their initial state.
2. If `W` is a ship frame, its parent frame's geometry (as in 1), through the ship's link.
3. Every ship whose frame's parent is `W`, and, when `W` is a ship frame, every other ship whose frame's parent is
   `W`'s parent: its vehicle section with its aperture states and lift offsets, `Deck`, and `Hull` unless the axis is
   inside that ship's grid; through the links.
4. A ship whose hull reach (`HullBox::reach`) plus the capsule's reach (`hc + h + r`) plus `|d|` is less than its
   distance from the walker is skipped (an exact integer bound; outcome-neutral).

Members are ordered: 1, 2, then ships by persistent id. Geometry of another frame is queried in **its** coordinates:
the sweep's start and end points are carried down or up the links exactly as a reframe carries a point (F4 row 9), the
capsule axis is carried as a direction (F8-7), and a hit's normal is rotated back (F4 row 6). A hit's fraction is
taken as found in the member's coordinates.

### 4.5 Sweeps

**Broad phase** (built once per pack section at session creation; outcome-neutral, so not a register value). A uniform
grid of 2,048 mm cubes over the section's `Deck` and `Hull` triangles (`Grid` separately); each cell lists the triangles
whose integer AABB meets it. A query's candidates are the triangles listed in the cells its AABB meets, deduplicated and
sorted by `(object, triangle)`. It is shared with F7, whose environment broad phase it is (WP-F4 §6); whichever PR lands
first owns `uc-rules/src/broad.rs` and the other uses it. A test checks that every query returns exactly the
AABB-overlapping triangles a brute-force scan returns.

**Narrow phase** (`contact::capsule_cast`, new beside `contact::capsule`). A capsule (segment `c ± u h`, radius `r`)
translating by `d` meets a triangle at the earliest `t ∈ [0, 1]` where the segment comes within `r`: the ray `c + t d`
against the Minkowski sum of the triangle, the segment and the ball. It is solved in closed form over that sum's
features: the two triangle faces at `± u h` and the three edge parallelograms, each offset by `r` along its normal
(plane hits inside the face); the six edges and three vertex segments as cylinders of radius `r` (quadratic); the six
vertices as spheres (quadratic). Roots use `libm::sqrt`; the earliest valid root wins; the normal is the feature's
(face normal, or the radial direction for cylinders and spheres). `contact::capsule` (the gate's bisection) is the
oracle: on 10⁵ random capsules and triangles, both miss or their hit distances agree within 10⁻³ mm and their normals
within 10⁻⁶ (PR 2 test). `contact::in_grid` and `walk` gain an axis parameter (default +Z, so the gate's queries are
unchanged).

**Coordinates.** Each query rebases on the start's floor millimetre `o` in the member's frame: triangle points `p − o`
(exact `i64`, then `f64`), the start `rem ÷ 3,600,000` (one IEEE division of the s-unit remainder) and the
displacement `d ÷ 3,600,000`. Only the fraction `t` and the unit normal leave the query.

**Initial contact.** A triangle the capsule already touches at `t = 0` (distance ≤ `r` + 10⁻⁹ mm) blocks only motion
into it: it is ignored when `d · n ≥ 0`, and hits at `t = 0` otherwise. So an intersecting walker (a door that closed on
it, a carriage that moved into it) may move out of or along the surface, never deeper (Declared; F4 PR 2's rule for
ships).

**Collide and slide** (at most 4 iterations, Declared):
1. Sweep the capsule by the remaining displacement `d_i` against the contact set; take the earliest hit over all
   members, ties to the first member, object and triangle.
2. No hit: move by `d_i` and stop.
3. A hit at `t`: move by `⌊t' · d_i⌋` per axis toward zero (F8-8), where `t' = max(0, t − 1 mm ÷ |d_i|)` (the **skin**,
   1 mm, Declared, F4's clearance `C`).
4. Remove the normal component from the remainder and from the velocity: `x ← x − n (x · n) ÷ 10¹²` with `n` the unit
   normal in ppm (F8-9), for `x = (1 − t') d_i` and for `vel`. Iterate.
After the fourth iteration the remainder is dropped. The walker's new position is the start plus the sum of the moves.

### 4.6 Ground, steps and slopes

**Walkable triangles.** A `Deck` or `Hull` triangle is walkable when its face normal, oriented to the frame's +Z, makes
an angle of at most `maxClimbAngle` (50°, Sourced) with the walker frame's +Z: `n_z ≥ cos(50°) |n|`, evaluated once per
triangle per member orientation in binary64 (F8-2). For the walker's own frame this is a table built at session
creation; for a member through a rotating or rotated link it is evaluated with the carried +Z at query time.
`minFallAngle` (50°, equal) and `minSlideAngle` (75°) are carried and unused: a non-walkable support makes the walker
airborne, and collide-and-slide makes it slide (Declared).

**The ground probe.** After collide and slide, when the walker was grounded at the tick's start and did not jump, or is
airborne with `vel_z ≤ 0`:
- a **sphere** of radius `r_g = min(groundTraceSpreadSizes) ÷ 2` (125,000 µm for Stand, Declared reading of the
  spread) sweeps straight down the frame's −Z, its lowest point from the collider's bottom (`feet + g`) to
  `feet − s`, with `s` the **snap distance**: the leg gap `g` when grounded at the start (stairs down), and
  `max(0, −vel_z)` s-units when airborne (this tick's fall);
- the first hit on a walkable triangle is the support (a hit at `t = 0`, geometry already inside the leg gap's top, is
  ignored); the feet move to the sphere's lowest point at the hit, rounded to the nearest s-unit (F8-10); `grounded ← 1`;
  the velocity's frame-Z component becomes the support's;
- no walkable hit: `grounded ← 0`.

So the walker **steps up** onto anything whose top lies within the leg gap (Stand 590 mm, Crouch 350 mm) and steps down
within it, without a separate step procedure: the capsule above the leg gap is what collides. This is the Declared
reading of §3.1.2. The feet rise to a new support in the tick they reach it; the samples' dead-reckoning rule sends
the step to observers (§7.5).

**Support velocity.** A support triangle of a lift carriage (§6.3) has the carriage's velocity this tick, and next
tick's `v_sup` is it; every other support has zero. A walker on a moving ship's exterior from outside its grid is not
carried (Declared; not on the route).

### 4.7 Stances

The input's crouch flag selects Crouch while held. Stand → Crouch switches at once (the crouched capsule lies within
the standing one). Crouch → Stand switches only when the standing capsule at the feet touches no triangle of the contact
set (a zero-length cast, distance > `r`); otherwise the walker stays crouched (`StandSquashed` is not modelled).
Ladder and Seated stances belong to their modes.

### 4.8 Zero and tilted gravity

- **Zero gravity** (`g = 0`): no ground is ever found, the walker is airborne and keeps its velocity; collide and
  slide still act (Declared; the client's zero-g traversal is out of scope).
- **Gravity not along −Z**: the capsule stays upright in the frame; `g`'s horizontal part accelerates an airborne
  walker and is ignored while grounded (Declared). Every walker frame on the route has its gravity along −Z (the
  hangar grids, the C2's grid).

### 4.9 Mode changes from the motor

Walking → Ladder by a mount action, Walking → Transition by seat or ladder events, and back, are §6's. The motor runs
only in Walking mode.

### 4.10 `Place`

`UC_WALK`'s action `Place` (§7.2) sets the frame, the feet and the facing; `vel ← 0`, `grounded ← 0`, Walking mode,
Stand; `discontinuity` += 1. The frame must be the walker's frame, its parent, or a ship frame whose parent is one of
those; the position must be admitted. It serves the game's spawn and automation teleports (`sc.FP.Teleport`). The next
tick's probe grounds it.

## 5. Frames: gravity and membership

### 5.1 Gravity in ship frames (amends WP-F5 §3.1)

F5's walk gains one row, before its content rows, for a **ship frame**: if the ship's `interior` grid has a nonzero,
non-inheriting gravity, the source is that grid with that vector, in the ship's frame, over the whole frame (the ship
frame's extent is its membership: an entity is in it only while inside the grid, §5.2). Otherwise the walk continues to
the parent, as today. The client's grid rule (WP-F5 §3.1, Sourced) applies unchanged; only the ship's own grid joins
it. Consequences: a walker aboard the C2 has −9.81 m/s² along the C2's −Z in a hangar and in deep space; a ship
parked inside another ship's frame takes the carrier's gravity (no route case). The ship's own flight sample is taken
in its parent frame and is unchanged.

### 5.2 Membership crossings (stage 6, walkers in Walking mode)

Let the **axis segment** be the capsule's, from `feet + hc − h` to `feet + hc + h`.
- **Exit.** A walker in a ship frame whose axis segment is outside the ship's `Grid` volume and farther than `r` from
  every `Grid` triangle (the whole capsule outside) relocates to the ship frame's parent.
- **Entry.** Otherwise, for each ship whose frame's parent is the walker's frame, in persistent-id order: the axis
  segment carried down the ship's link (F8-7) inside or touching its `Grid` volume (`in_grid`'s test) relocates the
  walker into that ship's frame; the first such ship wins.
- At most one crossing per tick. A walker in Ladder, Transition or Seated mode does not cross.
- A relocation is F5's `relocate` (WP-F5 §2.5): position, velocity and orientation carried link by link, the
  membership epoch incremented, refused untouched on any denial (and retried next tick). After it, `facing` is
  re-projected: the carried forward vector's frame-XY direction, `atan2` in binary64 to µdeg (F8-11), and
  `orientation` re-derived from it; a vertical forward vector keeps the old `facing`.
- **Hysteresis** (Declared): entry at the first touch, exit only when the whole capsule has left. A walker standing on
  the boundary cannot alternate, because the band between the two tests is the capsule's radius (360 mm standing) and
  a relocation moves a position by at most the reframe error (F3 §6, micrometres).

A walker in a content frame never leaves it by position (hangar grids are `WholeFrame`); only F5's body crossings move
it between content frames.

### 5.3 Ship → hangar, and the walk out at Lorville

- **c2_hangar** (WP-N4's fixture place, the automation scenario): the C2's frame is a child of the hangar's content
  frame (`environment_frames`, one per environment section). Walking down the rear ramp, the walker leaves the C2's
  grid and relocates to the hangar frame; walking back up, it enters the C2's frame.
- **The route** (`phase1_route`): the C2 lands in Lorville's XL top hangar (frame 4, under the city and Hurston,
  WP-F5 §1) and the walker walks out of the C2 into the hangar frame, the same crossing.
- **Hangar → body is not on the route.** The hangar's grid is `WholeFrame`, so a walker never leaves the hangar frame by
  walking, and the route has no Lorville city geometry (WP-F0 decision 6) to walk on beyond it. F8 reads WP-F0's
  "station → quantum → land → walk out" as walking out of the ship into the Lorville hangar (§13 Q1). A walker that
  leaves a body's grid (jumping off a station into space) follows F5's crossings.

### 5.4 Stale epochs

Three fences keep anything of an old frame or pose from applying after a switch:
- **Inputs.** `UC_WALK` is fenced by `(frame, membership)` in its header and `pose_epoch` in its payload: after a
  crossing or a seat transition, a command of the old epoch is a terminal `STALE`, never applied. The input latched
  before a crossing keeps its body-relative move for its hold, but its absolute facing stops applying at the crossing
  (§4.2), so nothing that depends on the old frame's axes acts in the new frame; a pose-epoch change ends the latch
  (Declared: without this the 50/s inertia law would brake the walker for the one or two ticks before the next input
  arrives, at every ramp crossing).
- **Samples.** A walking sample carries the frame, membership and pose epochs (§7.5); the registrar's board and every
  observer drop a sample older than one already applied, counted as stale.
- **Trusted transitions** apply only when their registrar epoch advances (§6.1).

"Zero stale-epoch applications" (§11) counts applied inputs and samples whose epochs are older than the walker's at
their tick: the receipts and the board's counters give it directly.

## 6. Traversal: doors, lifts, seats and ladders (PR 3)

### 6.1 Trusted transitions from the registrar

The game's exclusive actions stay where WP-N5 put them: registrar grants, decided by the registrar. The rules take
their outcomes as **system commands**, exactly as `UC_PILOT` takes FlightControl (WP-F4 §3):
- the host of a bound session reads the registrar's state for the resources of its entities each tick (one call,
  `Registrar::advance(tick, read)`, which already returns leases; its read list gains `Resource::Pose(actor)`, answered
  with the pose) and, when a resource's epoch or value has changed, submits the post-transition state as a system
  command for the next tick (source sequence and request zero, no lane, no receipt);
- it applies only when its epoch (for a lift, its epoch and revision) is greater than the stored one; a delayed copy is
  a terminal no-op;
- a bound session refuses these commands from callers (`UC_BAD_COMMAND`); an unbound session (corpus, offline)
  accepts them from its caller;
- each carries the registrar's **effective tick** of the transition (the tick the registrar decided it; `Lease` and
  `Pose` gain the tick of their last change), so every session derives the same timing from it, whenever it applies
  the command.

**Canonical resource ids** (Declared). A door or lift that is a pack aperture or lift of a ship has the registrar id
`rid(kind, ship, ordinal)`: the first 8 bytes, little-endian, of BLAKE3 in derive-key mode (`"UnrealCitizen resource
id v1"`) over `kind (u32) ‖ ship persistent id (u64) ‖ ordinal (u32)`, with 0 mapped to 1. The host computes the ids
of its ships' apertures and lifts itself, so no catalog is registered. `SCGrants::DoorId` returns `rid` for a door rig
mapped to a pack aperture (§9.5) and keeps today's id for an unmapped rig; the lift key likewise. Seats keep their
registered ids; `UcSeatSpec.reserved` becomes `pose`: the vehicle section's `Seat` pose ordinal + 1 (0: unknown, the
seat has no rules pose).

### 6.2 Apertures (doors)

- **State**, per ship and aperture: `target` (open or closed), `flip_tick`, `epoch`; at creation `target` = the pack's
  `initial_open` (absent = closed), `flip_tick` 0, `epoch` 0. The collision used at tick `k` is `target` when
  `k ≥ flip_tick`, else its opposite.
- **`UC_APERTURE`** (system command): ship incarnation, aperture ordinal, open, door epoch, effective tick. The door
  lease value is WP-N5's `1 + open + 2 · locked`; `open` is its bit. Applied when the epoch advances: if `open` differs
  from the collision in use, `target ← open` and `flip_tick ← max(k, effective + open_ticks)` (or `close_ticks`); if
  equal, any pending flip is cancelled (`target` ← the collision in use).
- So a door's collision changes when its clip ends (Declared, both directions): a walker cannot pass a door that still
  shows closed, and a closing door blocks once it has closed. A walker it closes on may only move out (§4.5).
- Apertures of content frames (hangar doors) stay at their initial state (Declared); ships' hull contact (F4) is
  unchanged.

### 6.3 Lifts

The lift's logic (queue, door handshake, gateway wait; WP-P5 §5) stays in the game under the `Lift` grant's holder.
What the rules own is **where the carriage is**, so every walker on it moves the same in every session.

- **State**, per ship and lift: `at` (stop), `leg` (none, or `from`, `to`, `start_tick`), `epoch`, `revision`.
- **Departure.** When `FSCLift` enters Moving, the holder writes a departure value (WP-N5's lift value with a new
  departing bit, 43, set; `at` = from, target = to, revision + 1) through `Use` on its lease. The registrar's
  effective tick of that write is the leg's start.
- **`UC_LIFT_LEG`** (system command): ship incarnation, lift ordinal, from, to, lift epoch, revision, start tick.
  Applied when `(epoch, revision)` advances and the carriage is at rest at `from` at `start_tick`; otherwise a no-op
  (Declared). A leg whose start precedes the tick it applies starts partway.
- **The profile** (Read: WP-P5's trapezoid with `a = MaxSpeed² ÷ (2 · EasingDistance)`; the client's shape is not
  traced). With `v` (µm/s), `E` (µm) and the leg length `L` (s-units), the distance from rest after `n` ticks is
  `A(n) = v² n² ÷ (4E)` s-units while `v n ≤ 120 E`, else `60 v n − 3,600 E`; the leg's duration `N` is the least
  integer with `2 A(N ÷ 2) ≥ L` (exact rational comparison); the carriage's offset from `from` along the lift's axis is
  `s(n) = min(A(n), L − A(N − n))` for `0 ≤ n ≤ N`, floored to s-units (F8-12), and `L` after; its velocity in tick
  `n` is `s(n) − s(n − 1)` v-units, exact. It is continuous, monotone and symmetric; a triangle when the leg is shorter
  than `2E`. C2 hold → top (7.375 m): `N` = 298 ticks (4.97 s; WP-P5's 4.96 s).
- **Geometry.** The carriage's objects (§3.2), authored at the rest stop, are translated by the carriage's
  displacement from the rest stop (`stop(from) − stop(rest)` plus `s(n)` along the axis; exact, along one pack axis)
  wherever the ship's vehicle section is in a contact set. Walkers standing on them are carried by `support_vel`
  (§4.6).
- **Obstruction** (Declared): the carriage does not push walkers. A carriage moving into a walker leaves it
  intersecting (it may move out); the game's existing leg check (`LiftPathObstacles`) is extended to refuse a leg
  whose swept carriage meets a walker's published capsule.
- **Lift grids**: the C2 carriage's own grid (`LocalGrid_Lift_Platform.cgf`) is recorded, not used: a rider stays in
  the ship's frame and is carried by its support (Declared; the client changes riders into the carriage's grid). At the
  ground stop the rider leaves the C2's grid and relocates to the hangar frame while standing on the carriage, which
  is still the C2's geometry (§4.4 member 3).

### 6.4 Seats

The registrar's seat grant installs the actor's pose `(seat, frame = ship, epoch + 1)`; release and expiry install
walking (`epoch + 1`) (`grants.rs`).
- **`UC_SEATING`** (system command): walker incarnation, seat (0: walking), ship id and generation, `Seat` pose
  ordinal, pose epoch, effective tick. Applied when the pose epoch advances; `pose_epoch` takes it in every case.
- **To a seat**: the walker relocates into the ship's frame if it is not there (§5.2's `relocate`); if that is refused,
  or the ship or pose is unknown, it is placed at the seat with `discontinuity` += 1. Then a **Transition** (§6.6) from
  its pose to the seat pose over the enter clip's ticks, ending Seated. Seat transitions start at the command's
  effective tick, partway when the command applies later, so every session agrees on them.
- **Seated**: the feet are the seat pose's origin, the facing its yaw, no collision, no motor; the ship's motion
  carries the walker.
- **To walking** (release or expiry): a Transition from the seat pose to the exit end over the exit clip's ticks,
  ending in Walking mode, Stand, grounded 0 (the probe grounds it next tick). An exit end that intersects geometry is
  left by the overlap rule (§4.5); the game checks clearance before it releases (§9.4).
- A transition arriving mid-transition starts from the current transition pose.
- **The game's seat sequence changes** (WP-N5's contract amended): the release is requested after Deploy and before
  the Exit clip (today it follows the clip), and the Enter clip starts on the claim's grant, so the canonical
  transitions and the clips start together.

### 6.5 Ladders

- **Mount.** `UC_WALK`'s action `MountLadder {ladder, end}` (§7.2), live and in Walking mode, grounded, in the frame
  of the ladder's ship: the horizontal distance from the feet to the end's attach point (the ladder's bottom or top,
  offset `playerHorizontalOffset` from its plane) within the end's auto-mount radius for the gait (walk radius for
  gaits 0–2, run radius for 3–5), the direction from the attach point to the feet within `approachAngle` of the
  ladder's outward normal at that end, and the facing within `facingAngle` of the direction toward the ladder; each
  angle compared by its cosine in binary64 (F8-2). Otherwise a terminal `DENIED`. Accepted, a Transition over the mount clip's ticks to the climbing pose at height `h0`
  (`mountClimbDistanceFromBottom` at the bottom; `height` plus the top mount clip's root rise at the top, as
  `SCLadderRuntime.cpp:140-143` reads it), then Ladder mode.
- **Climbing** (Read: `SCLadderRuntime.cpp:313-335`, with the sprint scales added). Ladder mode keeps the feet on the
  ladder line: `feet = base + offset + axis · h`. With `ρ` = the climb clip's root rise ÷ `animationTravelDistance`
  (metres per rung), the input's forward sign selects the target rate: up `movementSpeedUpwards · ρ`, down
  `movementSpeedDownwards · ρ`, or zero; at gait 5 the up and down targets are scaled by `movementSprintUpSpeedScale` and
  `movementSprintDownSpeedScale` (1.25 each; Sourced values, Declared use: the runtime ignores them today). The rate
  moves toward the target by at most `movementAcceleration · ρ` per second when the target is nonzero and
  `movementInertiaDecayRate · ρ` when it is zero (constant-rate approach, F8-13); `h += rate`, clamped to
  `[stopClimbDistanceFromBottom, height − max(stopClimbDistanceFromTop over the allowed exits)]`. With
  `userIgnoreStaticCollisions` false the climb is swept (§4.5, Ladder stance) and stops at contact.
- **Dismount.** At the top clamp with an upward target: a Transition over the top dismount clip to the ladder's top
  plus that clip's root displacement, for the first allowed top exit (back, left, right in that order; the C2 allows
  right only); then Walking. At the bottom clamp with a downward target: the bottom dismount likewise.
- Not modelled (Declared): jumping off, sliding, the use key's exit mid-ladder.

### 6.6 Transitions (Declared)

A Transition moves the feet in a straight line from `p0` to `p1` (both in the walker's frame) over `D` ticks:
`p(n) = p0 + ⌊(p1 − p0) · n ÷ D⌋` per axis (F8-14) for `n` ticks since the start, `vel = p(n) − p(n − 1)`; the facing
turns along the shorter arc in proportion (µdeg, same rounding); no collision; no crossing. At `n = D` the following
mode starts. The game plays the matching clip warped onto the same endpoints and timing (§9.3–9.4), so presentation
and rules start and end together; the canonical path between them is a line, which is what observers see.

## 7. Commands, publication and samples (ABI v3.3)

Capability `UC_CAP_WALK` = 32768. Record versions stay 3; every new array follows F1's extension rule.

### 7.1 `UC_CREATE` for a walker

Kind 3 (`UC_KIND_WALKER`), content = actor ordinal, frame, position (the feet, mm), velocity, orientation (a yaw
quaternion; anything else is denied). In a bound session a walker create's requested id must be `UcConfig.actor`
(`UC_BAD_COMMAND`). The walker starts in Walking mode, Stand, `pose_epoch` 1, airborne.

### 7.2 `UC_WALK` (21)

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
| `place_mm[3]` | `i64` (48) | Place: the feet in the target frame |
| — | (72–95) | zero |

- Values out of range or nonzero reserved bytes are `UC_BAD_COMMAND` at admission.
- Executed in log order: a fence that does not match is `STALE` (F1); a `pose_epoch` other than the walker's is
  `STALE`; an action that is refused (§4.10, §6.5) makes the command `DENIED` with nothing latched; otherwise the
  input is latched with `expires = tick + hold_ticks` and the action, if any, is executed once, `APPLIED`.
- The game sends one per frame with a hold of 6 ticks (§9.2); 60 ticks bound how long a disconnected client's input
  keeps moving its walker (Declared).

### 7.3 System commands

| Kind | Subject (header entity, generation) | Payload |
|---|---|---|
| `UC_SEATING` (22) | walker | `seat u64` (0), `ship u64` (8), `ship_generation u64` (16), `pose u32` (24), reserved (28), `pose_epoch u64` (32), `effective_tick u64` (40) |
| `UC_APERTURE` (23) | ship | `aperture u32` (0), `open u32` (4), `epoch u64` (8), `effective_tick u64` (16) |
| `UC_LIFT_LEG` (24) | ship | `lift u32` (0), `from u32` (4), `to u32` (8), `revision u32` (12), `epoch u64` (16), `start_tick u64` (24) |

Every other byte zero. Each is applied per §6 and has no receipt in a bound session (system commands), a receipt in an
unbound one (the corpus checks them).

### 7.4 Publication

- Walkers appear in the entity views and `UcMotion` like any entity (feet position, velocity, orientation).
- **`UcWalker`** (new array, 96 bytes, entity id order): `size u32` (0), `version u32` (4), `entity u64` (8),
  `generation u64` (16), `mode u32` (24), `stance u32` (28), `facing u32` (32), `grounded u32` (36), `pose_epoch u64`
  (40), `discontinuity u32` (48), `jump_seq u32` (52), `ladder u32` (56), `seat_pose u32` (60), `seat_ship u64` (64),
  `transition_end_tick u64` (72), `ladder_h i64` (80), reserved (88–95).
- **`UcLiftState`** (new array, 64 bytes, ship id then lift ordinal order): `size u32` (0), `version u32` (4),
  `ship u64` (8), `lift u32` (16), `at u32` (20), `from u32` (24), `to u32` (28), `start_tick u64` (32), `offset i64`
  (40, s-units along the axis from the rest stop), `vel i64` (48, v-units), reserved (56–63). Every lift of every live
  ship is listed.
- **`UcAperture`** (new array, 32 bytes, ship then ordinal): `size u32` (0), `version u32` (4), `ship u64` (8),
  `aperture u32` (16), `collision_open u32` (20), `flip_tick u64` (24). Only apertures whose state differs from the
  pack's initial one are listed.
- `UcBuffers` v3.3 and `UcPublication` v3.3 add the three triples, covered together; mixed coverage is `UC_INVALID`.
  Layouts asserted in Rust and C, as F4's.

### 7.5 Walking samples (re-sets the register's deferred row)

A **sample** is what an observer needs to place a walker: produced by the host of the walker's own session from
canonical state (never by Unreal), non-canonical itself.

**`UcWalkSample`** (104 bytes): `size u32` (0), `version u32` (4), `actor u64` (8), `entity u64` (16), `generation u32`
(24), `frame u32` (28), `membership u64` (32), `pose_epoch u64` (40), `tick u64` (48), `pos_mm[3] i64` (56, floor),
`vel_mm_s[3] i32` (80, half away, F8-15), `facing u32` (92), `mode u8` (96), `stance u8` (97), `grounded u8` (98),
reserved `u8` (99), `discontinuity u32` (100).

**Rate** (Declared). The host emits a sample at tick `k` when any holds:
- `k − last ≥ 3` (at least 20 Hz, the N5b rate);
- the frame, membership, pose epoch, mode, stance or discontinuity changed since the last sample;
- the last sample's dead reckoning is off by more than 25 mm: `|p_k − (p_last + v_last · (k − last))| > 25 mm`, exact
  in s-units (velocity in v-units times ticks is s-units), compared by squares in `i128`.
At most one per tick (60 Hz). 25 mm is half the observer criterion. Bandwidth: ≤ 60 × 104 B = 6.2 kB/s per walker,
typically 2.1 kB/s, against the ≤ 1 Mbit/s uplink question (§4 register, owner before Phase 2).

**The board.** Samples go to the registrar's board (`Registrar::post_walk`, non-blocking; `UC_BUSY` drops the sample
and the next rule fires again): one row per actor, the latest. A sample replaces the row when its `(generation, tick)`
is lexicographically greater; one at a greater tick of the same generation whose membership or pose epoch is below the
row's is refused as malformed; anything else is counted stale and dropped. One sender per actor makes ticks a total
order, so a sample of an older epoch can never replace a newer one. Observers read rows (`uc_registrar_walkers`,
new). The `UC_POSE` grant (`Resource::Pose`, `Action::Use`) is retired: refused with `UC_INVALID` under
`UC_CAP_WALK`; the registrar's `Pose` keeps `seat`, `frame` and `epoch` (its `x_mm` goes).

### 7.6 The observer (verification, `ucsim/src/observer.rs`, non-canonical)

The N4 observer H in Rust: a display delay of 200 ms; between the two samples that bracket the display time, cubic
Hermite on positions with the samples' velocities; the older sample converted into the newer one's frame through the
frame link at the newer tick when their frames differ (from the observing session's publication; in tests, the
sender's); no interpolation across a change of discontinuity or pose epoch (the newer sample is held); stale samples
dropped and counted. Its error at a display tick is the Euclidean distance from the sender's canonical feet at that
tick, in the sender's frame. Display ticks within 3 ticks after a discontinuity are reported apart, as N4 did.

## 8. The registrar: retention bounded (PR 3)

### 8.1 Policy (Declared; re-sets the register's deferred row)

- **Increasing ids.** Each actor's request ids increase: an admission whose id is not above the actor's highest admitted
  id is a retry (the same `(actor, id)` and request: the original admission) or `UC_INVALID`. The game already numbers
  requests this way (`++NextRequest[actor]`, `UCGrantSubsystem.cpp:329`). The session's lanes do the same (§1).
- **Retirement.** A decided request is retired — its admission, request and terminal forgotten — when
  `decided_tick + 1,200 ≤ tick` (two lease TTLs, 20 s), or when the actor holds more than 256 decided requests (the
  oldest first). Undecided requests are never retired; the shared queue bounds them (128, `UC_QUEUE_CAPACITY`).
  Retirement runs on the registrar's advance, by tick (`Grants::advance` for terminals, the transport's `State` for
  admissions), so the arbitration corpus stays deterministic.
- **Retired retries.** Each actor keeps a watermark: every id at or below it is retired. A retry of such an id returns
  admission code `UC_RETIRED` (13, new) and `observe` returns terminal `UC_RETIRED` with the resource's current view
  (holder, epoch, value, pose), so the client reconciles from state, as WP-N5's convergence rule already does. 1,200
  ticks exceed every retry horizon the game uses (acknowledgement retries within a frame, the 2 s seat-release
  reconciliation, the 0.5 s release retry, the 0.25 s held check).
- **Walking samples** are not requests: the board keeps one row per actor (§7.5).

### 8.2 The bound

For `A` actors ever attached and `R` resources ever leased (content-bounded: seats, doors, pads, lifts, Garage
entries, FlightControl per ship, poses per actor), the registrar holds at most:
`A × (256 × (admission 56 B + request 48 B + terminal 48 B) + watermark 16 B + pose 32 B + board row 104 B) +
128 queued requests + R × lease 40 B`, plus map overhead. The bound and the measured counts are reported through
`/grants/state` (new fields `retained`, `board`, `leases`, `actors`, `bound_bytes`).

### 8.3 Proof

A Rust test runs 216,000 ticks (one hour at 60 Hz) of four actors issuing claims, releases, renewals, door writes,
lift intents and retries (a seeded mix, retries up to 2,000 ticks late) with samples every tick: the retained counts
never exceed the cap, a retry inside the window returns its original outcome, one outside returns `UC_RETIRED`, and the
outcome of every non-retry request equals a reference registrar without retirement. The in-game hour run is §11 PR 4.

## 9. Unreal (PR 4)

### 9.1 Prerequisites and ownership

PR 4 needs, from F9: the game's session created with the scenario bundle, and placed ships created with their identity
by `Create` (WP-F0 row F9). If F9 has not landed those parts, PR 4 lands them under F9's contract (WP-F1 §6) and F9
rebases on them. The viewer (no `ucsim`) keeps CharacterMovement unchanged.

### 9.2 The walker driver and first person

- **Extension point** `ISCWalkerDriver` (`plugins/SCBridge/Source/SCBridge/Public/SCWalkerDriver.h`, Runtime module,
  no game dependency): when the game installs one for a character, `ASCFirstPersonCharacter` sets CharacterMovement to
  `MOVE_None`, turns its capsule's collision to query-only, and each frame takes its transform from the driver.
- **The game's driver** (`game/Source/UnrealCitizen/Private/Sim/UCWalkerDriver.cpp`) creates the walker at scenario
  start (`UC_CREATE` kind 3 at the player start, via `Place` on later spawns), sends one `UC_WALK` per frame (camera
  yaw as facing, move axes, gait from the key state with `FastRun` default, the jump sequence, crouch; hold 6 ticks;
  target the next admissible tick), and presents the walker: its frame resolved to the ship actor or the environment
  level, the feet interpolated between the two latest published ticks by the render time (presentation, ≤ one tick
  behind), the facing on the body, the camera at the stance's `viewOffset` (1.69 m standing, 1.0 m crouched) with the
  mouse's pitch and yaw applied directly to the camera. Nothing the driver reads from Unreal enters the session except
  as these commands.
- Retired in the game: the CMC profile literals for walking, `FindCapsuleSpot` as a walking support (kept as a spawn
  hint), fall recovery (a `Place` at the last spawn instead), the noclip offer (the automation's noclip stays a debug
  `Place`).

### 9.3 Lifts

`FSCLift` keeps its logic under the `Lift` grant. With the driver installed, entering Moving writes the departure value
(§6.3), and the carriage anchor follows the session's `UcLiftState` offset instead of the local profile; Arriving
starts when the published leg ends. Followers present the same published offset. The leg check also refuses a leg
whose swept carriage meets a walker's capsule.

### 9.4 Ladders and seats

- The ladder runtime requests `MountLadder` instead of mounting itself; while the walker is in Transition or Ladder
  mode it plays the clips on the body mesh, warped so the clip's root path starts and ends at the published transition
  endpoints and timing, and it no longer calls `SetActorTransform`, `DisableMovement` or `SetMovementMode`.
- The seat runtime claims and releases as WP-N5 specifies, with the order of §6.4; it plays the enter and exit clips
  warped onto the published transitions; `StandingClear` stays as its pre-check before the release.

### 9.5 Doors

Door rigs are mapped to pack apertures by the contact gate's rule (`UCContactGateTests.cpp` `MapDoors`: a clip aperture
by owner and fragment, else the placement entity's name, else the nearest closed-collision centre within 25 cm),
promoted to the game at ship placement; a mapped rig's door id is `rid` (§6.1). Unreal's door presentation is unchanged
(registrar-driven). An aperture with no mapped rig stays at its initial state in the rules. The 17 C2 apertures without
an Unreal door and the six Unreal doors without an aperture (WP-N6) are listed in the verification record with their
effect on the automation routes; PR 2's reachability test shows whether one blocks a route, and one that does is fixed
in the writer or the mapping, never by an exception in the rules. Ladders and lifts map by their entity id (§3.2),
seats by their `Seat` pose's id (the seat's port), all at ship placement.

### 9.6 The grant subsystem and routes

- Stops sending `UC_POSE` samples (`uc.Grants.PoseEveryTicks` retired); the session's host posts samples to the board.
- `/grants/state` gains the retention fields (§8.2); `/sim/walker` (new) returns the walker's publication, its
  sample counters (emitted, stale at the board) and the observer's error statistics; `/sim/walk` drives scripted input
  for the automation.
- Automation tests: `UnrealCitizen.Walk.{Create, Input, Place, Lift, Ladder, Seat, Door, FrameSwitch, Observer}`;
  `SCBridge.Lift.*`, `SCBridge.Doors.*`, `SCBridge.Seat.*`, `SCBridge.FirstPerson.*` (viewer, CMC) stay green.

## 10. Determinism

Everything that enters state is an exact integer, F4's quantised arithmetic, or one of these `f64` paths, each
quantised once:
- the narrow phase and `in_grid` (binary64 from integers rebased near the query; `+ − × ÷ √` and `libm::sqrt`): a
  fraction and a ppm normal leave it;
- the walkability test per triangle (binary64 once per triangle and orientation);
- `cos`/`sin` of the facing and `atan2` for the re-projection (`libm`).
The canonical build's no-FMA contract (`docs/04-persistent-universe.md` §3) covers them. The broad phase and the
contact-set ordering are integer. **Witnesses** in `scripts/check_determinism.ps1` (a `walk` line each): the capsule
cast on 1,000 seeded cases (fractions as bits, normals); a 10-minute walk on the C2 pack (state hash every 600 ticks);
a jump; a stair climb; a ramp crossing; a lift ride; a ladder; a seat entry and exit; a frame switch both ways.

### 10.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F8-1 | DataCore `f32` → µm, µm/s, ppm, µdeg; clip durations → ticks | prep (writer) | half away from the exact value; durations up | §3.4 |
| F8-2 | walkability `n_z ≥ cos(maxClimbAngle) · |n|` | once per triangle and orientation | binary64 comparison | — |
| F8-3 | facing → `(cos ψ, sin ψ)` ppm; the yaw quaternion `(0, 0, sin ψ/2, cos ψ/2)` · 2³⁰ | per facing change | half away; F4 row 8's canonical sign | unit scale |
| F8-4 | direction normalisation `⌊m · 10⁶ ÷ ⌈√(f² + r²)⌉⌋`; `v_des` per axis | stage 3 | integer `isqrt` up; truncate | `|v_des| ≤ s` |
| F8-5 | inertia step `(v_des − u) · k ÷ (6 · 10⁷)` | stage 3, grounded | half away | `k ≤ 6 · 10⁷`; products < 2¹⁰⁰ |
| F8-6 | `v_j = 60 · ⌊√(2 |g_z| h)⌋` | at a jump | floor | `< 2⁴⁰` |
| F8-7 | a point or direction carried across a link for a query | per query | F4 row 9 | F4's link bounds; a refused carry drops that member for the tick |
| F8-8 | a sweep's move `⌊t' · d_i⌋` | stage 3 | toward zero | `|move| ≤ |d_i|` |
| F8-9 | slide `x − n (x · n) ÷ 10¹²` | stage 3 | half away | `|x| < 2⁶³` |
| F8-10 | ground snap: the feet at the probe sphere's lowest point | stage 3 | nearest s-unit, half away | within the probe's span |
| F8-11 | facing re-projection `atan2` → µdeg | at a relocation | half away, mod 360° | — |
| F8-12 | lift offset `s(n)` | per lift per tick | floor | `≤ L` |
| F8-13 | ladder target `speed_ppm · rise_µm · 60 ÷ travel_ppm` v-units (sprint scale ppm applied after, ÷ 10⁶); per-tick step `rate_ppm · rise_µm ÷ travel_ppm` (µm/s² are v-units per tick); `rate ← rate + clamp(target − rate, −step, step)` | once per ladder at session creation; the clamp per tick | half away; the clamp exact | `|rate| ≤ |target|`; products < 2⁹⁰ |
| F8-14 | transition position and facing | Transition mode | floor | between the endpoints |
| F8-15 | sample velocity → mm/s; position → floor mm | per sample (non-canonical) | half away; floor | `i32` |

## 11. Tests and exit checks

### PR 1 — data
- The archive test of §3.5, green on LIVE `4.10.201.48085`; the selected stance GUIDs and every §3.1 value printed.
- Codec round trips, admission refusals at each bound (§3.4) with the field named, requirements refusing a ship
  without `interior` and a walker without `actor`, an older bundle refused before play.
- Prep writes the actor pack and the interior sections for `c2_hangar`, `golem_showcase` and `phase1_route`;
  `scenario-verify` passes; digests equal on both targets (`check_determinism.ps1`, pack lines).

### PR 2 — the motor (synthetic packs committed with `uc-pack`'s fixtures, plus ignored real-pack tests at prep)
- **Speeds.** On a flat synthetic deck, each gait and direction reaches `v_des` exactly (the inertia law's fixed
  point) and within three ticks to 1 % (5/6 per tick); forward sprint 432,000,000 v-units (7.2 m/s), strafe at RunFast
  251,100,000 (5.58 × 0.75), crouched forward RunFast 138,000,000 (2.3). Stopping: within three ticks to 1 %.
- **Jump.** The §4.3 witness exactly (1,894,609,200 s-units apex, landing on the starting floor), and no jump when
  airborne, without `useJump`, or at zero gravity.
- **Steps.** A step of 589,999 µm is climbed, one of 590,001 µm blocks (Stand); 349,999 / 350,001 µm crouched; a
  staircase of 0.2 m rises climbed up and down at RunFast without leaving the ground; a 0.6 m drop leaves the ground
  and lands.
- **Slopes.** Ramps of 49.99° and 50.01° (by integer rise and run): walkable and not; on the steeper the walker slides
  down; on the walkable it climbs at speed.
- **Collision.** Walls at every heading: no position closer than the skin minus 10⁻⁶ mm to any triangle after any tick
  (an independent exact distance check); sliding along a wall at 30° keeps the tangential component; corners (two and
  three walls) never penetrate; a capsule placed intersecting moves out and not in.
- **Narrow phase against the oracle** (§4.5), and the broad phase against brute force on the C2 pack (ignored test) and
  a synthetic one.
- **Gravity.** A walker in a synthetic ship frame with a −9.81 grid stands in deep space; without an `interior` grid
  it floats; in a rolled ship with its own grid it stands on the ship's deck.
- **Membership.** 20 crossings down and up a synthetic ramp across a grid boundary: exactly 20 relocations, each
  membership increment once; a walker standing still on the boundary for 3,600 ticks: no relocation; a moving parent
  ship (500 m/s, 5°/s roll as N4): the walker's frame-local motion is bit-identical to the same walk in a stationary
  ship, and stepping out inherits the ship's point velocity exactly as F4's `relocate`.
- **Stale epochs.** Inputs submitted for the old membership after a crossing and for the old pose epoch after a
  `UC_SEATING`: all `STALE`, none applied.
- **Real C2 (ignored, at prep).** The N4 corridor loop (21 × 8 m hold, 39 laps scripted as waypoints with the gait
  changes and a jump per lap) completes; the ramp crossings to the hangar of `c2_hangar` and back; reachability of
  every automation waypoint (lift doors, the ladder foot and top, the pilot seat's entry point, the ramp).
- **ABI and checkpoint.** v3.2 and v3.3 callers; mixed coverage refused; restore of every mode at every boundary
  replays identically; the golden encoding; checkpoint refusals of each §2.4 rule.
- **Corpus.** New model-independent cases (`walk-*`): flat, stairs, slope, jump, wall slide, frame switch, place.
  `check_determinism.ps1` equal on both targets.
- **Cost.** µs per walker-tick (release, Windows and Arch), 1,000 walkers on the C2 pack spread over the hold and the
  hangar, walking and turning, p99, against a **25 µs** budget (Declared: 32 walkers per hub, the owner's crowd cap,
  at 0.8 ms per 16.7 ms tick); session-creation time of the broad phase for the C2 and the route bundle. A miss is
  reported and investigated before PR 3.

### PR 3 — traversal and the registrar
- **Doors.** A closed aperture blocks; after `UC_APERTURE` open it still blocks through tick `effective + open_ticks − 1`
  and is passable from `effective + open_ticks`; close likewise; a delayed older epoch is a no-op; a walker closed in moves out.
- **Lift.** Hold → top on the C2 pack: the offset equals §6.3's formula every tick (an exact rational oracle), `N` = 298;
  a rider's feet follow the carriage to the micrometre of the carriage offset plus its probe rounding, and arrive
  standing; a rider at the ground stop relocates to the hangar frame; a leg that applies late starts partway; an
  out-of-order leg is a no-op.
- **Seats.** Claim → Transition → Seated at the seat pose; release → exit end; expiry likewise; a transition
  interrupting a transition; the walker carried while the C2 flies (seated, the frame-local pose bit-identical).
- **Ladders.** The C2 ladder (7.25 m, right-only top exit): mount at the foot from inside the radius and refused from
  outside it or facing away; climb at the scaled rate; dismount at the top to the right exit; and down again.
- **Resource ids.** `rid` on fixed vectors; the host submits exactly one system command per registrar transition.
- **Samples.** The rate rule's cases (3-tick floor, every change kind, the 25 mm dead-reckoning trigger exactly at
  and beyond 25 mm); the board's ordering and stale count; `UC_POSE` refused under `UC_CAP_WALK`.
- **Observer.** Over the scripted traversals on the C2 pack (corridor loop, ramp switch, lift both ways, ladder up and
  down, seat in and out) with N4's channel A (60–140 ms, reordering, 200 ms buffer): **maximum error ≤ 50 mm** on
  continuous traversal, reported per traversal with p50/p99/max; channel B (20–400 ms) for the stale counters.
- **Retention.** §8.3's hour test; the arbitration corpus equal on both targets, re-baselined for the retired
  `UC_POSE` samples (WP-N5's walking-sample cases become board cases) and for any case that retries past 1,200 ticks,
  each change reviewed with the rule change (WP-N2).

### PR 4 — Unreal (the F0 exit check; `viewer/verification/WP-F8.md`)
- **Automation green** on `c2_hangar` (and the route scenario's C2 at Lorville for the walk-out): the door check (rear
  ramp closed, opened, walked through), the lift (hold call, Top Deck, ride, walk out; and the ground stop), the ladder
  (walk-in mount at the foot, climb, top exit), the seat (enter the pilot seat, stand up, floor contact), driven by the
  existing RPC routes and `walk-spike.ps1`'s traversal checks ported to the walker driver; the end positions recorded
  as N4 did. The viewer's `SCBridge.*` suites green (CMC).
- **Frame switch.** 20 ramp crossings in `c2_hangar` with the scripted walker: 20 relocations, 20 membership increments,
  **0 stale applications** (receipts: every old-epoch `UC_WALK` is `STALE`; the board: stale samples counted, none
  applied), 0 duplicate or missed crossings.
- **Observer.** The Rust observer over the game's sample stream during the automation and a 10-minute corridor loop:
  **≤ 50 mm** maximum on continuous traversal (`/sim/walker`).
- **Registrar over an hour.** One hour of scripted play (the corridor loop, a door cycle and a lift cycle every
  minute, the seat every five minutes with renewals while seated): `/grants/state` sampled every minute; retained
  counts never above §8.2's caps and flat after the first 20 s window, `bound_bytes` and the process's private bytes
  reported, no growth trend across the last 50 minutes.
- **Cost and feel.** The game-thread cost of the driver (≤ 1 ms p99, as F9's bridge budget) and the walker step in the
  live session; input-to-display latency measured (one tick plus interpolation). The owner walks the C2 (§13 Q3).

## 12. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| Walking samples (re-sets the deferred row) | `UcWalkSample` 104 B; at least every 3 ticks, on any epoch, mode, stance or discontinuity change, and when dead reckoning is off by > 25 mm; at most 60 Hz; velocity in mm/s; from the host, to a per-actor board | **Declared** (N4's velocity recommendation) |
| Registrar retention (re-sets the deferred row) | ids increasing per actor; decided requests retired after 1,200 ticks or beyond 256 per actor; `UC_RETIRED` with the current view; samples on a one-row-per-actor board | **Declared** |
| Walker stances | Stand = first row matching `{Stand, NoWeapon}` (`Stand_NoWeapon`), Crouch, Ladder, Seated; unarmed | values **Sourced** (DataCore, `sub_142f32530`); selection **Declared** |
| Capsule reading | radius `size.x`, half-segment `size.z`, centre `heightCollider`; `size.y`, `pivot` unused | names **Sourced** (`sub_145b86550`, `sub_145a0aa40`); reading **Declared** |
| Leg gap and steps | `g = hc − h − r` (Stand 590 mm, Crouch 350 mm) is the step-up and snap-down height | **Declared** |
| Ground probe | sphere of radius `min(groundTraceSpreadSizes) ÷ 2` (125 mm), from `feet + g` to `feet − snap` | **Declared** |
| Walkable slope | per-triangle face normal within `maxClimbAngle` (50°); `minFallAngle`, `minSlideAngle` unused | value **Sourced** (`sub_145b7d3b0`); test **Declared** |
| Velocity law | grounded: `u += (v_des − u) · k Δt`, `k` = `inertiaAccel` accelerating, `inertia` otherwise (50/s), capped at 1 per tick; airborne: gravity only (`airControl`, `airResistance` 0) | rates **Sourced** (`sub_145b7d3b0`); law **Declared** |
| Gaits and scales | six gaits from the stance's speeds, default `FastRun`; strafe, strafe-forward and backward scales by direction class; zero-speed fallback | values **Sourced**; selection **Declared** |
| Jump | `√(2 |g_z| jumpHeight)` (0.5 m), grounded Stand or Crouch, by sequence number | height **Sourced**; law **Declared** |
| Walker skin and slide | 1 mm skin (F4's `C`); 4 slide iterations | **Declared** |
| Walk input | hold 1–60 ticks; commands fenced by frame, membership and pose epoch; facing absolute in µdeg; a latched move survives a membership change, its facing does not; a pose-epoch change ends it | **Declared** |
| Walker order | walkers step after every other entity, each reading ships' end-of-tick poses | **Declared** |
| Membership | enter a child ship's frame when the axis segment touches its grid volume; leave when the whole capsule is outside; Walking mode only; one crossing per tick after F5's | **Declared** |
| Ship grid gravity | a ship frame's own nonzero, non-inheriting grid gravity (`physicsGrid`) over the whole frame; amends WP-F5 §3.1 | value **Sourced** (`sub_142785270`, `sub_142987550`, F5's grid rule); extent **Declared** |
| Apertures | collision flips at `max(apply, effective + clip ticks)` both ways; environment apertures fixed | durations **Sourced** (clip, `DoorAnimationSpeed`); timing **Declared** |
| Lift profile | `A(n)`, `N`, `s(n) = min(A(n), L − A(N − n))`; straight axis-aligned shafts; legs from departure writes | `MaxSpeed`, `EasingDistance` **Sourced**; shape **Read** (WP-P5); the rest **Declared** |
| Lift riders | carried by the support in the ship's frame; the carriage grid unused; the carriage never pushes | **Declared** |
| Seats and ladders | linear transitions over clip durations to data endpoints; ladder rate as `SCLadderRuntime`'s reading | durations, endpoints **Sourced/Read**; transitions **Declared** |
| Canonical resource ids | `rid(kind, ship, ordinal)`, BLAKE3 derive-key, zero → 1 | **Declared** |
| Walker admission | §3.4's bounds (1,024 apertures, 64 lifts, 64 stops, 64 ladders per vehicle) | **Declared** |
| Session limits | 65,536 non-initial aperture states, 4,096 non-rest lift states per session; encoded sparse | **Declared** (re-measured with the interest mesh, as F1's limits) |
| Rounding | rows F8-1 to F8-15 | **Declared** |
| Observer and gates (verification) | 200 ms display delay, Hermite, N4's channels; 50 mm; cost 25 µs p99 per walker-tick | verification only |

## 13. Owner questions

1. **"Walk out" at Lorville.** F8 reads WP-F0's gate as walking out of the C2 into the Lorville XL top hangar (§5.3).
   Walking onto Hurston beyond the hangar needs city geometry (cut by decision 6) and terrain collision.
   *Recommendation:* the hangar reading for Phase 1.
2. **Unarmed capsule.** The walker uses the `NoWeapon` stance rows always (radius 0.36 m); drawing a weapon (WP-P2's
   armed first person) does not change the capsule. *Recommendation:* yes for Phase 1; armed stances with on-foot
   combat.
3. **Feel.** The data gives near-instant acceleration (50/s: full speed in 50 ms), a 0.59 m step and no air control.
   F8 follows the data; the owner walks the C2 in PR 4 and may ask for a declared change through the register.
   *Recommendation:* follow the data, as the flight reference does (D21).

## 14. What stays Declared

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Capsule reading of `size`, `heightCollider`; `size.y`, `pivot` unused | 3.1.2 | the client reads them otherwise | a different capsule; the crouched capsule (x 0.37 vs y 0.41, pivot 0.1/0.15 m) the most exposed |
| Leg gap as step height | 4.6 | the client steps lower (it has no step field) | the walker climbs up to 590 mm where the client might not; observers covered by the sample rule |
| Ground probe sphere and snap | 4.6 | the client's spread probes differ | edge and slope support differs at the margin |
| Inertia law | 4.3 | the client's step differs | acceleration curve differs within ~50 ms |
| Jump law | 4.3 | the client scales jump by gravity otherwise | different apex at other gravities; 526 mm at 1 g by the integrator |
| No air control, no drag | 4.3 | the client's console tuning (`pl_jump.airControl.*`) | no steering in the air |
| Zero and tilted gravity | 4.8 | a walker in zero-g or tilted gravity | it floats; no zero-g traversal |
| Unarmed stances | 3.1.1 | a drawn weapon | capsule 0.36 m instead of 0.39 m |
| Walkers after ships; no walker–walker contact | 4.1 | crowds; a ship moving next to a walker | walkers pass through each other; a walker sees a moving ship at its end pose |
| Membership band and one crossing per tick | 5.2 | a walker on a grid boundary | no chatter; a fast walker crosses one boundary per tick |
| Latched move across a crossing; facing held | 4.2, 5.4 | every ramp crossing | the walker keeps moving relative to its carried facing for up to the hold (6 ticks in the game) until an input of the new membership; mouse turns in those ticks apply late |
| Aperture timing; environment apertures fixed | 6.2 | a door mid-clip; a hangar door | collision changes at the clip's end; hangar doors stay as authored |
| Lift profile, legs, riders, no pushing | 6.3 | the client's ramp shape; a walker under a carriage | up to the profile's difference in position; the leg check refuses such legs |
| Transitions as lines | 6.6 | seat and ladder clips | observers see a straight path; the presentation plays the clip |
| Ladder subset | 6.5 | jump-off, slide, mid-ladder exit | not available |
| Sample rate and board | 7.5 | always | ≤ 6.2 kB/s per walker |
| Retention policy | 8.1 | a retry later than 20 s | `UC_RETIRED` and a reconciliation from state |
| Ships' exterior not carrying | 4.6 | a walker on a moving ship's outside | not carried |

## 15. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `docs/pu/simulation-pack.md` | kinds 6 `actor` and 7 `interior`; requirements; `scenario-verify`; `actor-pack` |
| 1 | `WP-F0-phase1-plan.md` "Required sections", row F8 | a ship requires `interior`, a walker `actor`; F8's scope includes the two sections |
| 1, 2, 3 | `docs/04-persistent-universe.md` §4 | each PR's rows of §12 |
| 2 | `WP-F1-entity-registry.md` §1, §3, §4 | `Kind::Walker`; encoding version 4, checkpoint v6; ABI v3.3 (`UC_CAP_WALK`, `UC_WALK`, the walker create, `UcWalker`) |
| 2 | `WP-F5-gravity-atmosphere.md` §3.1 | the ship-frame grid row |
| 2 | `docs/04-persistent-universe.md` §2.2, §3 | walking is the Rust motor; the `TG_PostPhysics` hook no longer samples a CMC pose in the game |
| 3 | `WP-N5-fenced-grants.md` (N5b contract) | `UC_POSE` retired; the board; seat order (release before Exit); `rid` door and lift ids; the lift departure value; retention and `UC_RETIRED` |
| 3 | `WP-F1-entity-registry.md` §3 | `UC_SEATING`, `UC_APERTURE`, `UC_LIFT_LEG`, `UcLiftState`, `UcAperture` |
| 4 | `WP-P5-lifts.md`, `WP-P6-seats-ladders-boarding.md` | under the walker driver, the carriage follows the published offset; ladders and seats present transitions |
| 4 | `WP-F0-phase1-plan.md` row F8 | the exit check as measured (§11 PR 4) and §13's answers |

## 16. Out of scope

- Walker–walker contact, on-foot combat, armed stances, prone, swimming, zero-g traversal and EVA, mantling and
  ledges, sliding, fall damage (Phase 2 and later).
- Walking on terrain or a city, hangar → body walking (§5.3), the hangar's ship elevator and personnel elevator, hangar
  doors in the rules.
- Witnessing and server replay of walkers (Phase 3); cheat checks on `Place`.
- Remote walkers in the game (Phase 2's network): the observer is a verification tool in F8.
- Ladder jump-off, slide and mid-ladder exit; lift bends.
