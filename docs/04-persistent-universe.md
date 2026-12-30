# Persistent universe — architecture and plan

Status: **Phase 0 complete; exit review signed off by the owner (2026-11-30).** The Shipping half of the Lifetime gate
passed on a Shipping package of `c2_hangar` the same day (owner request; §6). WP-N1a implements the local Rust simulation session; WP-N1b runs it in the UnrealCitizen game (`viewer/verification/WP-N1.md`); WP-N5b routes seats, doors, pads and Garage retrieval through fenced grants in the game (`viewer/verification/WP-N5.md`); WP-N6b writes the simulation pack at prep and passes the Contact gate (`viewer/verification/WP-N6.md`). Decision record: D20 in `docs/02-implementation-plan.md`. Phase 0 work
packages: WP-N1 … WP-N7 (`docs/work-packages/`). The exit review's dispositions are the Status column of §4; the owner's
decisions are in §8.

UnrealCitizen pivots from a single-player game to a **multiplayer persistent universe (PU)**. Parts of the owner's
earlier Rust project **Orrery** (`github.com/baadc0de/orrery`, MIT, studied at commit `afc8eef`) are reused where they
earn their place. The analysis behind this document is in `docs/pu/studies/` (two independent studies by Codex Astra
and Fable, a cross-examination round, and a review of the Rust ↔ Unreal boundary). Claims there cite Orrery paths
relative to a local clone (`out/orrery`, gitignored).

## 1. The target and the first slice

**Trajectory (binding).** Eventually **10,000 concurrent players per shard**, largely **without dedicated simulation
servers**, on a fixed budget of **six Hetzner servers** (Intel Core Ultra 7 265, 64 GB RAM, 10 Gbit), **three** of them
with datacenter NVMe. The first slice may be small; the architecture must reach the target by scaling changes, not by
a rewrite.

**First slice.** Spawn a ship on a space station, fly in space and in atmosphere, quantum-travel (FTL) from the station
to the vicinity of a planet or moon, land; several players see each other; logging off and back on restores the
character's and the ship's position and state. Under the game direction (D23, `docs/05-game-direction.md` §10) the
planet or moon is a generated body from a fixed seed, not a Star Citizen location, and the station is a fleet station
(a Star Citizen station interior stands in until fleet stations exist).

**Platforms.** Windows clients only (Win64, the UE 6 fork, D24). All six servers run headless Linux; no Unreal runs on
a server. Determinism is gated on exactly two targets: `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu`.

## 2. Architecture

A central Unreal server cannot carry 10k players on six boxes: both studies find it 2.6–4× short on CPU (bandwidth
fits: ≈ 3 Gbit/s egress). The chosen design moves simulation authority to the players' machines:

- **A deterministic Rust core** runs inside the game (`ucsim.dll`), on the Linux servers and in headless bots: the same
  rules give the same results everywhere. It is built from Orrery's protocol, core and simulation-host ideas plus a
  new UnrealCitizen ruleset (`uc-rules`).
- **Each player's machine leases authority** over its own avatar and ship (Orrery-style leases, fenced, arbitrated by
  the persistence service). Exclusive actions (seat, door, pad, Garage retrieval) go through a fenced grant.
- **Unreal is the client**: input, presentation, local walking feel. Its NetDriver, replication and Iris are not used.
- **The six servers** run identity, coordination, lease arbitration and durable storage (`persistd` with FoundationDB),
  relays, a server-side verifier, and hub hosts that relay and witness crowded areas rather than simulate them.

Rules that hold from the first line of code: no Unreal world coordinates in saved or sent state (only frame id plus
frame-local integer position); no gameplay mutation outside a core command; no ship motion from Chaos or
variable-delta code; no Unreal replication, even temporarily; every entity addressed by a persistent id; every
authority change through a lease.

### 2.1 Persistence

`persistd` with **FoundationDB from Phase 2** (owner, 2026-11-29). `persistd` requires FDB for authority by default and
in any production deployment; its only exception is the explicit `--allow-volatile-leases` flag "for local development
or tests" (`orrery_persistd/src/bin/persistd.rs:1062-1064`). Its lease registrar lives inside its cell actors, so the
arbiter and the store are one component. Phase 2: one FDB process on box 1. Phase 4: FDB triple redundancy across the three NVMe
boxes, so an acknowledged exclusive action survives losing any one storage host. Fallback if that gate fails:
PostgreSQL behind `persistd`'s existing store traits (`LeaseStore`, `FenceStore`, `CheckpointStore`,
`IntentExecutor`), never a second arbiter.

Write volume at 10k: ≈ 97 GB/day of state (two entity records per player every 5 s plus critical actions). Signed input
logs are a separate term (up to 2.7 TB/day if all kept), so they are sampled or kept for a short window.

### 2.2 Walking aboard a moving ship

Slice 1 seats players while a ship is under way. For walking, the first attempt keeps CharacterMovement: on the walking
player's client the ship is held fixed in position and orientation and the rest of the universe moves. Frame
membership, seats and doors stay in Rust; the avatar pose is sent in ruleset units from day one. If the WP-N4 gate
fails, a frame-local capsule motor in Rust replaces CMC. Either way the motor arrives before witnessing or on-foot
combat. Known constraint: the engine refuses to attach a static component to a non-static parent
(`Engine/Source/Runtime/Engine/Private/Components/SceneComponent.cpp`, `NoStaticToDynamicWarning`), so exterior content under a moving root must
be movable.

WP-N4 (2026-11-29, `viewer/verification/WP-N4.md`, after Codex Astra's cross-review): **the §6 Walking criteria pass,
the full brief fails, so the Rust capsule motor becomes a Phase 1 work package.** On the C2 with a synthetic exterior,
CharacterMovement walked a 10-minute corridor loop at 500 m/s with 5°/s roll with no additional capsule error (identical
at the logged precision; injected 1 mm and one-tick errors are detected), the lift, ladder, door and seat automation
stayed green, and the scripted frame switch matched every crossing to one switch with no stale application. It fails
on the frame time of outward views over terrain: +20–22 % p99 against stationary controls frozen at the same in-flight
poses, render-thread bound (corridor views +3–6 %, open space +8 %). The linear 20 Hz observer also exceeded 50 mm
(53 mm) on the ladder's exit clip, equally in the stationary control: avatar samples carry velocity (integer mm/s) and
remote display interpolates with it (33 mm max). Collidable exterior content cannot move with the root: 0.9 ms p99 at
144 terrain bodies, 11 ms at 2,304 (about 4.7 µs per body on this fixture).

WP-F8 PR 2 (#107): **walking in the rules is the Rust capsule motor** (`crates/uc-rules/src/walk/`, with doors, door
sensors and lifts as rules: `docs/work-packages/WP-F8-capsule-motor.md` Part A). The game still walks with
CharacterMovement; its switch to the motor is WP-F8 PR 4, after WP-F9.

### 2.3 Rollback and claims

No rollback driver in the slice. Claims on shared state are **pessimistic** (the client waits for the grant), because
Orrery's leases otherwise assume optimistic claims with rollback (`orrery:docs/adr/0007-authority-and-leases.md:14`).
Required now: stable event ids, state install on authority transfer, a reserved contact-group claim. A rollback ring
(Orrery's #1052 driver) is ported when ship-to-ship contact arrives.

### 2.4 Cheat checking

Operator validation of exclusive transitions plus sampled replay of signed logs, in shadow mode until the
false-positive gate passes. Full server replay of every core entity is switched on only if a benchmark shows the flight
ruleset at ≤ 3 µs per entity-tick and verdict lag ≤ 1 s p99 with ≥ 30 % headroom.

## 3. The Rust ↔ Unreal boundary

Reviewed by Codex Astra ("amend", `docs/pu/studies/astra-ffi-review.md`); this section is the amended design.

**Language split by who owns the decision.** Canonical rules are Rust: anything that must survive logoff, look the same
to every player, or be checked for cheating (flight, gravity, quantum legs, landing contact against the simulation
pack, frame membership, interaction decisions). The session and service layer (clock, transport, leases, persistence
I/O, witness transmission) is async Rust; grants and observations enter the rules at a sealed tick. Unreal-facing game
code is C++: input, camera, animation, sound, VFX, streaming, mobiGlas and HUD, the prep adapter, and CMC walking in
the slice (a sampled pose with limited trust). Opening a door is a C++ input handler, a Rust rule that decides the
target and the tick, and a C++ animation that follows.

**Why Rust for the core.** `persistd` links the game ruleset at link time (`orrery_persistd/Cargo.toml:41-42`); Orrery
routes transcendental maths through the pure-Rust `libm` so platforms agree to within tolerance bands; the Linux
verifier must reproduce each decision from inputs and content alone, so the rules cannot use Chaos, CMC or UObjects.

**Bounded inline calls, asynchronous execution.** Unreal makes short, non-blocking calls to submit a batch of commands
and to copy out a publication; one sim owner applies commands at ticks. Orrery's host handle requires serialized calls
(`orrery_sim_host.h:25-26`), so it lives behind that owner and is never shared between threads.

| Function | Contract |
| --- | --- |
| `uc_get_api` | Stable bootstrap export; negotiates function-table size and capabilities. |
| `uc_create`, `uc_create_with_pack` | Create live or offline sessions with the toy content or a supplied versioned pack. Validate rules and configured content identity before admission. [Simulation pack v2: typed sections](pu/simulation-pack.md) |
| `uc_create_at` | The creates with a start label: the tick of the session's first state (`docs/07-sky-and-weather.md` §5). |
| `uc_connect` | Starts asynchronous admission; negotiated wire, rules and content identities reported through status. |
| `uc_submit` | Non-blocking batch admission with per-command status; accepted records copied before return. |
| `uc_read` | Copies one coherent publication since a cursor into Unreal-owned buffers. Too small: returns sizes, advances nothing. Cursor expired: resync with a full baseline. |
| `uc_status` | Connection, tick, lease state, queue pressure, publication age, terminal error. |
| `uc_diagnostics` | Pops the next timestamped send of the local loopback; `UC_NO_DATA` when there is none (N1). |
| `uc_registrar_create` / `uc_registrar_destroy` / `uc_registrar_seats` | The process registrar (N5): a token, a delivery delay in ticks and a seat catalogue; several may live at once. Destroy returns `UC_BUSY` while a session is attached. `uc_registrar_seats` adds seat mappings to a live registrar (N5b). |
| `uc_grant_submit` / `uc_grant_read` | Fenced grant operations (claim, release, use, renew, set) on a session attached to a registrar, and one resource and actor read atomically, with a request's terminal result once sealed (N5). |
| `uc_schedule` | The live scheduler's timeline: sealed and next admissible tick, its deadline, the origin since the last discarded debt (N1b). |
| `uc_stop` / `uc_destroy` | Stop is idempotent under saturation; destroy completes after readers detach and workers join. |
| offline `uc_step` / `uc_checkpoint` / `uc_restore` | Exclusive, serialized offline ownership for tests and replay. |
| `uc_lane_receipt` | A lane's latest terminal receipt, kept with its duplicate marks and checkpointed with them: recovery of a receipt lost across a resync (F1). |
| `uc_run_corpus` | Replays a corpus log through the live admission path: each command submitted after its `admit_after` tick is sealed (F1). |
| `uc_create_strict_with_pack` | WP-F9 §7.1: the only strict attachment (live, bound); its actor's ship resources live under incarnation handles. |
| `uc_registrar_register` / `uc_registrar_retire` | WP-F9 §4: a handle per live ship incarnation with its exact rows; retirement releases and removes everything under it. |
| `uc_admitted_counts` | WP-F9 §5: the session's admitted commands and its attachment's first grant admissions, counted at admission (the game's audit). |
| `uc_content_count` / `uc_content_item` / `uc_content_id` | WP-F9 §7.2: the session's vehicles, environments, destinations, bodies, seats and content frames, so the game decodes no pack. |
| `uc_sun` / `uc_local_sun` | Without a session: the direction to the sun over a body at a tick; the local hour and the next sunrise and sunset at a place on it (`docs/07-sky-and-weather.md` §5). |

**Session ABI v3 (WP-F1, `docs/work-packages/WP-F1-entity-registry.md` §3).** Every number named below (capability
bits, command kinds, event codes, read tiers, record sizes, function slots, the encoding, checkpoint and rules
versions) is allocated in [`docs/pu/allocations.md`](pu/allocations.md), which also lists what is reserved and planned.
- **Registry.** The session holds a registry of entities (ships, bodies and walkers) by persistent id, with generations,
  tombstones and a frame tree. Every session starts empty; entities come from `Create` commands, under a requested id or
  a minted one.
- **Commands.**
  - `UcCommand` is a 176-byte record: the 80-byte header and a 96-byte payload union (thrust, create, reframe, seat,
    pilot, demand, quantum order, walk, door order, lift call).
  - The header's entity is the lane: the subject, a create's requested id, or zero to mint.
  - Admission checks only shape, lanes and timing.
  - Every precondition (live target, generation, frame, membership epoch, limits) is checked when the command executes,
    in log order. Each accepted command ends in exactly one terminal receipt, which carries a generation and a result
    (a create's id).
- **Positions.** Exact on the motion lattice (WP-F4): s-units (1/3,600 µm) per axis, published as the floor millimetre
  plus the sub-millimetre part in sixtieths; `UcMotion` carries the exact remainder.
- **Flight (v3.2, WP-F4 §5, `UC_CAP_FLIGHT`).**
  - `UC_PILOT` (19) carries the registrar's post-transition pilot state and applies only when its epoch advances the
    ship's. It is trusted input: a session bound to a registrar refuses it from callers and submits the registrar's
    FlightControl transitions itself (no lane, no receipt). Bound sessions accept commands, but not the world's
    test-seat claims.
  - `UC_DEMAND` (20) names the ship's occupied pilot and epoch, a mode and a hold of 1 to 600 ticks.
  - `UC_CREATE` carries an orientation; entity views fill orientation and angular velocity.
  - `UcMotion` (96 bytes; exact remainder, v-units, w-units) and `UcActuation` (88 bytes) arrive with `UcBuffers` v3.2
    (120 bytes) and `UcPublication` v3.2 (128 bytes), covered together.
- **Quantum (v3.3, WP-F6 §8.1, `UC_CAP_QUANTUM` = 32,768).**
  - `UC_QUANTUM` (21) carries `UcQuantumOrder` (pilot, epoch, action 1–6, a destination for Target only; 24 of the 96
    payload bytes; the header's `frame` and `frame_epoch` zero, as for `UC_PILOT` and `UC_DEMAND`); applied only for the
    ship's occupied pilot, a bound session's own actor. A refused order on a live ship is `DENIED` with
    `result = (21 << 32) | code`, code 1–21 (WP-F6 §4.4); the generic subject outcomes keep result 0.
  - `UcQuantum` (104 bytes, one per ship) arrives with `UcBuffers` v3.3 (136 bytes) and `UcPublication` v3.3 (136
    bytes: `quantum_count` and a reserved word), covered together; every field is a function of the stored state.
  - Quantum events (`UcEvent.code` 64–71: spooled, calibrated, calibration lost, departed, arrived, aborted, dropped,
    ready) follow the tick's command events, `actor` and `request_id` 0. `UC_EVENTS_PER_TICK_MAX` = 196,992 (3 × 128 +
    3 × 65,536) bounds a tick's events and the checkpoint validator's watermark (`tick × UC_EVENTS_PER_TICK_MAX`).
  - **The counter exhaustion policy** (declared): every call that advances a session (`uc_step`, the live worker's
    tick, `uc_run_corpus`) checks for the whole call, before any mutation, that it cannot exhaust the tick, the
    watermark, the publication serial (one kept for `uc_stop`) or a bound registrar's final tick; a refusal is
    `UC_INVALID` and makes the session terminal. `uc_schedule` reports `next_tick = 0` at the last tick.
- **Walking (v3.4, WP-F8 §7, `UC_CAP_WALK` = 131,072).**
  - A walker is entity kind 3; `UC_CREATE` creates one, its content the ordinal of its `actor` section.
  - `UC_WALK` (22) carries `UcWalk` (72 of the 96 payload bytes: the pose epoch, the move in ppm, facing, gait, jump
    sequence, crouch, a hold of 1 to 60 ticks, an action), fenced by the header's frame and frame epoch and the
    payload's pose epoch. `UC_DOOR_ORDER` (24, `UcDoorOrder`, 24 bytes) and `UC_LIFT_CALL` (25, `UcLiftCall`, 24 bytes)
    name the ship in the header (`frame` and `frame_epoch` zero) and the acting actor in the payload. Command 23 is
    reserved for `UC_SEATING` (WP-F8 Part B) and refused at admission. A walker command's `DENIED` has result 0 (no tagged refusal; also for a
    never-created id); a mismatched frame, membership epoch, generation or pose epoch, or a destroyed id, is `STALE`.
  - `UcWalker` (176 bytes, one per walker; bytes 68–175 reserved for Part B), `UcLiftState` (80 bytes) and
    `UcAperture` (48 bytes) arrive with `UcBuffers` v3.4 (184 bytes) and `UcPublication` v3.4 (152 bytes), covered
    together; `UcStatus` v3.4 is 104 bytes (72 before).
  - `UC_CAP_WALK_GRANTS` = 262,144 is defined for Part B and never advertised. The event bound is unchanged.
- **Extension rule.** Every record under the rule publishes its sizes in the header (`UC_*_SIZE_V3_*`). The
  checkpoint ceiling is published as `UC_CHECKPOINT_MAX_BYTES`.
  - Inputs accept a published size, or a larger one with a zero tail.
  - Outputs take the caller's size and receive the largest published prefix that fits.
  - Publication arrays carry aligned strides.
  - An optional array (the tombstones are the first, v3.1; the motions and actuations, v3.2; the quantum array, v3.3;
    the walker, lift and aperture arrays, v3.4) is used only when both the
    buffers and the publication header cover it; mixed coverage is `UC_INVALID`.
  - `UcCursor` and `UcConfig` are frozen for the major.
  - **"v3.n" names a read tier**: the n-th published size of `UcBuffers` and `UcPublication` (`UC_BUFFERS_SIZE_V3_n`),
    which a caller selects per `uc_read` call. It is not a version that is negotiated, and it has no constant of its
    own: `UC_ABI_VERSION` stays 3. Each tier so far was added with publication arrays (the tombstones; the motions
    and actuations; the quantum array; the walker, lift and aperture arrays) and for nothing else; `UcStatus` grew
    with tier 4 as its own published size (`UC_STATUS_SIZE_V3_4`). *Accepted by the owner, 2026-12-04* (unwritten until then;
    WP-F9 PR 1 and WP-F8 PR 3 were planned this way without saying so): a tier is
    added only with a publication array; new function slots, new standalone records and new capability bits add
    none, and a caller finds them from `UcApi.size` and `UcApi.capabilities`; filling reserved bytes of a published
    record is announced by a capability bit (as `UC_CAP_WALK_GRANTS` is reserved to announce `UcWalker`'s), not by a
    tier.
- **Resync** delivers a full baseline: the client replaces its view and retires what is absent.

**Registry encoding (the state hash; checkpoint v8, magic `UCN1CP08`, WP-P5).**
- **Format.** Little-endian. A `u32` encoding version (5, WP-F8; 4 was WP-F6's, 3 WP-F3's), then four parts in this order, each prefixed by its
  byte length (`u64`). Rows are in ascending id order.
  1. **Counters:** the mint cursor (`u64`) and the frame allocator (`u32`).
  2. **Tombstones:** a `u32` count, then `(id u64, last generation u32)`.
  3. **Frames:** a `u32` count, then each frame:
     - its id, parent and kind (`u32` each: root 0, content 1, ship 2);
     - its owner (`u64`): a ship frame's ship; for a content frame its environment section's ordinal + 1 (up to
       2³²), zero for none (WP-F4 §6, so content that binds a frame otherwise refuses the checkpoint); zero for the root.
       A session's content frames follow from its bundle (`uc_rules::content::bundle_frames`), so the pack digest
       identifies them: its `world` section's frames (world frame k is content frame k + 1, WP-F3 §6), or without one,
       one per environment section at the root's origin (environment section i is content frame i + 1);
     - its epoch (`u64`);
     - its translation (three `i128`, in s-units; zero for root and ship frames, whose translation is their owner's
       position);
     - its orientation (four `i32`, `(x, y, z, w)` scaled by 2³⁰, v3): a content frame's canonical quaternion
       (canonical sign, `|q·q − 2⁶⁰| ≤ 2³⁴`); exactly `Quat::IDENTITY` for the root and ship frames (a ship frame's
       orientation is its ship's). Any other words are a malformed row. A content link is the rigid transform
       `p = T + Rq(c)` with F4's quantised matrix; reframes through it are within the error bound of WP-F3 §6.
  4. **Entities:** a `u32` count, then each entity:
     - its id (`u64`), generation, kind (ship 1, body 2, walker 3), content and frame (`u32` each; a walker's content is
       its `actor` section's ordinal);
     - its membership epoch (`u64`);
     - its position (three `i128`, in s-units) and velocity (three `i64`, in v-units);
     - its orientation (four `i32`, `(x, y, z, w)` scaled by 2³⁰) and body angular velocity (three `i64`, in w-units);
     - for a ship, also:
       - its own frame (`u32`) and the seat holder `(id u64, generation u32)`;
       - its pilot `(holder u64, epoch u64)`;
       - its latched demand: a `u32` flag (0 none, 1 present), and when present the authorising pilot and epoch
         (`u64` each), linear (three `i64`), angular (three `i32`), mode (`u32`) and expiry tick (`u64`);
       - its last actuation summary: mode (`u32`), demanded and applied (six `i32` each);
       - the model state: tag (`u32`), length (`u32`), bytes.
       - its quantum state (v4, WP-F6 §8.2): `state`, `spool`, `target` (`u32` each), `target_tick`, `calibration`,
         `cooldown_end`, `sample_requirement` (`u64` each), `sample_cos` (`i32`), `sample_flags` (`u32`), a leg flag (`u32`);
         with a leg (Transit only): `route_frame`, `destination` (`u32`), `departure_tick` (`u64`), `start` and `delta`
         (three `i128` each), `length` (`i128`), `v0` (`i64`), `n1`, `n2`, `h`, `c` (`u32`), `t` (`i128`), `cut`,
         `index` (`u32`), `w`, `wb` (`i128`), `rem` (three `i128`), `origin_frame` (`u32`), `origin_pos` (three `i128`)
         and `origin_q` (four `i32`): 56 bytes, plus 324 for a leg.
       - its **aperture rows** (v5, WP-F8 §2.4, §6.2): a `u32` count, then each entry `ordinal u32`, `locked`,
         `target`, `by_sensor` (`u8` each, 0 or 1), `sensor_last u64`, `sensor_delay u32`, `since u64`, `credit u32`,
         `ccredit u32`, `settled`, `deferred` (`u8` each): 37 bytes;
       - its **lift rows** (v5, §6.3): a `u32` count, then each entry `ordinal u32`, `phase`, `at` (`u32`), `at_offset`
         (`i64`, s-units from the rest stop along the lift's axis), `dest` (`u32`), `to_offset` (`i64`), `start` (`u64`),
         `n` (`u32`), `retry_stop` (`u8`), `dir` (`i8`), the queue's `count` (`u8`, at most 5) and that many `(stop u8,
         source u16, since u64)` in insertion order, then `disp` (`i64`): 55 bytes plus 11 per queued stop.
       - **Sparse, with ordinals**: in each list the ordinals are strictly increasing and below the vehicle's aperture
         (lift) count, and an entry is present **exactly when its row differs from its initial row** (§6.2: the authored
         target, the free door's authored lock, settled, every tick and credit 0; §6.3: Idle at the rest stop, offset 0,
         nothing queued, `dir` 0), so equal states have equal bytes.
     - for a walker (v5, WP-F8 §2.2), after the common fields: `mode`, `stance`, `facing` (µdeg), `grounded` (`u32`
       each), `pose_epoch` (`u64`), `jump_seq` (`u32`), `discontinuity`, `transition_seq` (`u64` each), `reacquire`
       (`u32`); a `u8` support tag (0 absent, 1 present, exactly when `grounded = 1`), then `section_kind` (`u32`: 1
       vehicle, 2 environment), `owner` (`u64`: the ship's id, or the content frame's), `generation`, `object`,
       `endpoint` (0 rest, 1 open), `triangle` (`u32` each) and `support_vel` (three `i64`, v-units); a `u8` input tag,
       then `move_ppm` (two `i32`), `facing`, `gait`, `jump_seq`, `crouch`, `hold_ticks`, `frame` (`u32` each),
       `membership`, `pose_epoch`, `latched_at` (`u64` each); then four `u8` tags reserved for F8 Part B (ladder,
       remount, transition, seat), 0. A flag or tag of any other value is a malformed row.
- **Global reserves** (WP-F8 §2.4): the live ships' apertures at most 65,536 and their lifts at most 4,096 in total, so
  the sparse lists hold at most that many entries; `Create` of a ship beyond either is `DENIED` and restore recomputes
  both totals from the live ships' vehicle sections. The encoding's ceiling (`uc_rules::encoding::MAX_BYTES`) counts
  them, and `UC_CHECKPOINT_MAX_BYTES` is 405,289,256.

- **The state hash** is BLAKE3 over this encoding. Diagnostics hash each part on its own.
- **Golden test.** `crates/uc-rules/tests/world.rs` (`canonical_encoding_golden_bytes`) pins one registry's encoding
  byte for byte, written from this specification rather than from the encoder.
- **Witnesses.** The corpus records each part's hash, so a difference names its part (`a_change_names_its_part`).
- **Restore.** A restore decodes within the session limits and validates before installing:
  - frame chains reach the root without a cycle;
  - ship frames have their ships;
  - seat holders are live bodies of their generation;
  - orientations are canonical, angular velocities within ±2⁴⁰ w-units, positions within the admitted range;
  - each ship's model tag is the build's model and its state decodes; latched demands and actuation summaries are in
    range;
  - WP-F6 §8.2 (the restore policy: well-formed and closed under stepping, the writer trusted for history): every
    quantum field in range, every derived value equal to its recomputation (the leg's route, plan, cursors, position and
    velocity by the execution's own expressions), the kept reachability bounds (`k_min`, `k_dep`, the early cooldown,
    the spool and calibration bounds, the created state at pilot epoch 0); every live ship's membership and own-frame
    epochs equal; a pilot epoch of 0 without a holder; a latched demand's remaining hold at most 600 ticks and its
    epoch in `1 ..= pilot epoch` (WP-F6 §15);
  - tombstones are disjoint from live ids;
  - the counters are valid;
  - the encoding is canonical.

Records: `ApiInfo`, `Config`, `CommandHeader` + typed payloads, `Admission`, `PublicationHeader`, `Frame`, `EntityView`,
`Receipt`, `Event`, `Cursor`, `BufferSet`, `Status`. Commands carry entity generation, source sequence, request id,
intended tick, frame and authority epoch. Commands get two receipts: accepted now, applied or granted at a tick later.
Publications carry frame ancestry, entity generations, epochs, tick, source sample times and an event watermark; remote
entities keep source history to bracket the display time (at 60 Hz ticks and 20 Hz sends one network interval spans
three ticks). Occupancy, door targets, frames and existence are rebuildable from a full view; events carry only
transitions and effects, with epoch, generation, tick, ordinal and request id. Never across the boundary: callbacks
into UObjects, Unreal mutating sim state, Chaos answering a canonical query, Unreal types, global coordinates,
allocators, or native C layout used as a signed network format.

**Clock and frame.** One Rust scheduler owns ticks; transport has its own send deadlines; stale-input expiry, bounded
catch-up and lease loss after suspension are defined. No fixed latency promise. Live deadlines sleep on the high-resolution timer, independent of the process's system timer resolution (N1b). Two tick hooks: latch one publication in
`TG_PrePhysics` ahead of vehicle, seat, lift and character movement; sample the final frame-relative capsule pose in
`TG_PostPhysics`, before the camera manager updates (`Engine/Source/Runtime/Engine/Private/LevelTick.cpp:1752-1849`).

**Lifetime, failure, versions, build.** The DLL lives for the process, a session for a game instance (each PIE client
owns one); one explicitly sized I/O runtime. Replacing the DLL needs an editor restart. Every C entry catches panics; a
worker panic stops authoritative output and publishes a terminal error. ABI, wire protocol, rules, simulation content
and replay format have separate identities. Toolchain, target triples, features, lockfile, overflow behaviour and CPU
baseline are pinned; no `target-cpu=native` in canonical builds. The header is generated by cbindgen as
`crates/scbridge-ffi/include/scbridge.h` already is; UI reads hand-written `USTRUCT` view models refreshed once per
publication. `ucsim.dll` ships with the packaged game (unlike `scbridge.dll`) and is owned by the game project, not
`plugins/SCBridge`, which only gains the two tick hooks as extension points.

**Version numbers: when each one moves.** The numbers are in [`docs/pu/allocations.md`](pu/allocations.md); this is
the rule for each, read from the constants' history (2026-12-04). The two marked *accepted* were unwritten until then
and were accepted by the owner on 2026-12-04.
- **Registry encoding** (`uc_rules::encoding::VERSION`): moves when the bytes an existing registry encodes to
  change. Every package that added state to the grammar changed those bytes and moved it: 1 (WP-F1), 2 (WP-F4), 3
  (WP-F3 PR 1), 4 (WP-F6 PR 2), 5 (WP-F8 PR 2). One case is open: WP-F8 PR 3 fills tags that PR 2 reserved and writes
  as 0, and its brief (§15.2) keeps encoding 5 only if every PR 2 checkpoint restores unchanged, else takes the next
  number; that PR states which. From WP-F6 on, the PR that moves the encoding adds the projection to the previous one
  (`project_v3`, `project_v4`) and freezes the previous run as a corpus baseline (WP-F6 §12).
- **Checkpoint magic** (`UCN1CP<nn>`): moves whenever the encoding moves, and when the checkpoint's own framing or
  what its validator accepts changes. It moved with the encoding from v3 (WP-F1) through v7 (WP-F8 PR 2). WP-P5 takes
  v8 for the lift restore validation change. An older checkpoint is refused by its magic; there is no migration.
- **`RULES_VERSION`** (`RulesetId::version`, `UcConfig.rules_version`) — *accepted (owner, 2026-12-04):* it names the state grammar, and
  moves in the PR that moves the registry encoding, as it did with WP-F1 (2), WP-F4 (3), WP-F6 (4) and WP-F8 PR 2
  (5). (WP-F3 PR 1 moved the encoding to 3 and left it at 3: the one exception, before the rule.) It is not a
  behaviour version. A change of outcomes without a change of grammar (WP-F5's gravity and aerodynamics, WP-F7 PR 1's
  admission) leaves it alone: any change to the canonical sources changes the **rules digest** (BLAKE3 over the
  canonical sources and the flight model's tag), a session and a checkpoint are refused on either the version or the
  digest, and such a PR classifies its corpus changes instead (the `NEW_*` and `CHANGED_*` lists of
  `uc-conformance/src/rebaseline.rs`). Regenerate the Windows witnesses with `UC_REBASELINE=1` and
  `scripts/test.ps1 -Package uc-conformance -Lib -Filter corpus_files`.
- **Read tier ("v3.n")**: the extension rule above. **`UC_ABI_VERSION`** moves only for a change no published size
  can express (a command that needs more than the 96-byte payload, a frozen record).
- **Pack `(kind, schema)`**: a new layout of a kind is a new schema of that kind; the container magic moves only with
  the container's layout (`docs/pu/simulation-pack.md` "Versioning").
- **`RecordFormat`** (the prepared record) — *accepted (owner, 2026-12-04):* `docs/work-packages/WP-F10-scenario.md` §3 "When
  `RecordFormat` moves". **`StampFormat`** moves when the level writer changes (same section).
- **`CACHE_FORMAT_VERSION`** (`crates/scviewer-core/src/cache.rs`): moves for what the cache key cannot see (a
  consumer-visible format change, a change in a helper outside `CACHED_BYTES_SOURCES`); the key hashes the sources on
  that list (`docs/development/prep.md`);
  the constant's comment keeps the history.

**Canonical builds (N2).** The workspace pins Rust 1.100.0 with rustfmt and clippy. The replay gate uses
`x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu`, resolver 2, the committed Cargo.lock,
`--no-default-features` and `-Ctarget-cpu=x86-64`. Of the four canonical crates only `uc-rules` defines an optional feature, `rebaseline` (test-only).
Their manifests select serde derive, BLAKE3 defaults, libm and rand_chacha without default features.
Canonical math uses explicit integer overflow semantics and portable libm for continuous math. The toy saturates
position and velocity. Plain integer overflow wraps in all profiles for these crates, so a missed operation has
the same behaviour in tests and shipping. FMA contraction, explicit `mul_add` and host-specific CPU flags are
outside this build contract.

**The rules digest.** `RulesetId.version` follows the accepted `RULES_VERSION` rule above (the state grammar, not
behaviour). `RulesetId.digest` seals the canonical crates' sources byte for byte (`uc-rules/build.rs`: every `.rs`
file under `src` of `uc-pack`, `uc-protocol`, `uc-core` and `uc-rules`, their test modules included, and their
manifests) and changes with any edit, results or not; it is what distinguishes two rule sets of one version. A
checkpoint is restored only under the digest that wrote it. A change that keeps results (performance, comments, tests)
therefore also invalidates stored checkpoints and is allowed without a version bump only while no checkpoint outlives a
build (Phase 1); its PR states "digest changes, version and corpus unchanged". From Phase 2 a checkpoint carries the
version and a migration rule instead.

**The floating-point mode.** The rules' binary64 arithmetic is bit-identical across the two targets only under the IEEE
defaults, and on x86-64 that mode is the SSE control register MXCSR, which belongs to the calling thread: inside the
Unreal process a plugin or a driver may leave flush-to-zero, denormals-are-zero or another rounding mode set. Rust may
not change MXCSR's control bits itself (leaving them changed outside one `asm!` block is undefined behaviour), so the
library never writes MXCSR and the caller owns the environment:
- **The contract.** Every call requires the default x86-64 SSE mode: MXCSR's control bits at `UC_MXCSR_DEFAULT`
  (`0x1F80`: every exception masked, round to nearest, FTZ and DAZ off); the sticky exception flags (`UC_MXCSR_FLAGS`,
  bits 0–5) may be anything.
  - **On Windows** that is the caller's obligation under the platform calling convention: the x64 convention requires
    the caller to have MXCSR's standard control bits at a call unless the callee is documented to expect otherwise
    ([MXCSR in the x64 calling convention](https://learn.microsoft.com/en-us/cpp/build/x64-calling-convention?view=msvc-170#mxcsr)).
    A caller that enters in another mode has broken the platform ABI before any of our code runs; no compiled entry,
    Rust or C, can make that call sound, so we add no assembly trampoline per export (review r2, declined).
  - **On Linux** it is a **ucsim precondition**: the System V x86-64 ABI only obliges a callee to preserve the control
    bits it was given, so a caller may legitimately run in, for example, `FE_DOWNWARD`
    ([System V AMD64 ABI §3.2.1](https://gitlab.com/x86-psABIs/x86-64-ABI/-/blob/master/x86-64-ABI/low-level-sys-info.tex)).
    ucsim documents that it is not such a callee: it requires the default mode.
- **Detection, not a guarantee.** Every `uc_*` entry point but `uc_get_api` reads MXCSR (`stmxcsr`) and refuses a call
  made in another mode with `UC_BAD_FP_MODE` (11, a return code announced by `UC_CAP_FP_MODE`, no version change),
  before it reads an argument or touches any state: on detection nothing runs, nothing is touched and no output is
  written (`uc_create`'s handle included) (`crates/ucsim/src/fpmode.rs`). This is best-effort detection of a caller
  that breaks the contract.
- **The bootstrap is exempt** and computes nothing a mode could change. `uc_get_api` runs no rules code, so any client
  can negotiate and read `UC_CAP_FP_MODE`. The built-in contents it names (the toy, the world toy and the route bundle)
  are checked-in bytes included at build time (`crates/ucsim/builtin/`), so negotiation and creation only copy and hash
  fixed data (review r3: a first negotiation under round-down used to cache another toy digest for the process).
- **Compatibility.** Clients in the default mode, which is every conforming Windows caller, see no behavioural change.
  A caller in another mode now gets code 11 from every v3 operation but the bootstrap: on Windows only callers that
  violate the platform ABI; on Linux also an existing client that runs in a directed rounding mode (or with FTZ or
  DAZ), which the platform convention allows and the previous library served. Such a client sets the default mode
  around its ucsim calls.
- **The live workers** are spawned by Rust, so they start in the platform default (on Linux they inherit the creating
  thread's environment, which the entry check has accepted); debug builds assert it at start and before each tick (a
  failed assertion is a worker panic, the session's terminal `UC_PANIC`).
- **The game's call scope meets the contract.** Every call the game makes goes through `UCSim::Call`
  (`game/Source/UnrealCitizen/Public/Sim/UCSimFpMode.h`), which holds a `UCSim::FScopedCanonicalFpMode` for the call:
  `_mm_getcsr`, `_mm_setcsr(0x1F80)`, the call into the DLL (opaque, so no floating-point code moves across it), then
  the saved value restored exactly.
- On other architectures every mode is accepted.

## 4. Orrery code and its assumptions

Orrery code enters UnrealCitizen as **copied directories** in `crates/`, never as a submodule: only what a work
package needs, when it needs it, after checking it is relevant. Each copied file keeps the MIT notice and a header
naming its origin (`orrery afc8eef`, original path). **No Orrery limit or assumption is carried over quietly**: each is
reviewed against UnrealCitizen assets, Star Citizen data, and the owner. The owner accepted provisional adoption for
Phase 0 (2026-11-29: "I accept provisional adoption of orrery assumptions", answering a question that named 1 mm,
1 mm/s, 64-bit positions, 60 Hz ticks and 128 m cells). Values marked *provisional* enter Phase 0 as they are; the
four named values carry that decision directly, the others the general acceptance. Every provisional value gets a
final disposition (adopt, replace or defer, with the evidence) at the Phase 0 exit review (§6), signed off by the owner.

**Exit review (owner sign-off 2026-11-30).** The Status column now carries each disposition. *Adopt* rests on a passed
Phase 0 gate; *defer* names the phase and the measurement that decides the value; *replace* names its successor.
Values a later work package changes are re-registered here by that package.

| Orrery value | Where (Orrery) | Check against | Status |
| --- | --- | --- | --- |
| Position lattice 1 mm, `i64` per axis | `orrery_core/src/quantize.rs:14-40` | Range is ample; is 1 mm enough for gear contact and seat sockets? | **adopt**: Contact gate, rounding moves a face ≤ 0.87 mm, inside 2 mm; gear contact agreed on the C2 and the pad |
| Velocity lattice 1 mm/s | `quantize.rs:24` | Ship SCM/boost and quantum speeds from DataCore; slow docking | **re-registered by WP-F4**: the docking-creep condition failed on it (a 1 mm/s creep while yawed 30° is unrepresentable), so the motion lattice below replaces it, still 64-bit |
| ~~Orientation, angular rate quanta~~ (defined by WP-F4: the "Orientation" row of the second table) | interiors spike (yaw only) | Flight-controller angular limits; full 3-axis orientation | new design, defined by the Phase 1 6-DOF flight package |
| 60 Hz tick | Orrery R10 | Flight feel at the game's speeds | **adopt**: Scheduling gate; fast approach uses swept contact, quantum progress runs along a route; flight feel checked in Phase 1 |
| 20 Hz sends | Orrery D16 | Uplink budget; whether quantum and parked states need any rate | **defer → Phase 2**: re-measured with real sockets and the uplink budget |
| 128 m interest cells | `orrery_protocol/src/cell.rs:58` | Sized for a 1 km arena; ships cross a cell in under a second; **owner expects this to be the hardest fit** | **replace** with frame-dependent interest: 128 m membership with room, portal and pad membership in hangars and interiors; 512 m and 1,024 m trial edges for atmospheric and SCM traffic; quantum progress along the route with explicit arrival crossings; sizes measured in Phase 3 (WP-N3: a Gladius at boost crosses 128 m in 0.25 s) |
| 27-cell neighbourhood, 24 high-rate entities, 1–4 Hz proxies | `orrery_spatial/src/config.rs:40-46` | Interest at station, space and planet scales | **defer → Phase 3**: tied to the replaced cell model; sized with the interest mesh and measured fan-out |
| Strong lease TTL 10 s = 600 simulation ticks at 60 Hz, expires at the start of the deadline tick | `orrery_persistd/src/lease.rs` (`LEASE_TTL_MS`), N5a `uc-rules/src/grants.rs` | Pilot disconnect during descent, pad recovery, duration of seated play | **adopt for Phases 1–2**: Authority gate; re-checked in Phase 2 against pilot disconnect during descent |
| Weak competing-unpark refuse window 150 ms (9 ticks), parked strong-owner grace 3 TTLs (30 s), heartbeat 2.5 s | Orrery `lease.rs` (`CLAIM_HERD_DAMPER_MS`, `STRONG_PARK_GRACE_MS`), ADR 0007 | N5a uses non-stealable strong grants until release/expiry. Expiry permits immediate competition with a fresh fence. Contact-group authority and lease renewal need separate review. | **defer → Phase 2** (no timer implemented for these three values) |
| Lease renewal: the holder renews (`UC_RENEW`, same fence) when 300 of the 600 TTL ticks are left (every 5 s); a denied renewal or a lease seen held elsewhere is lost; the held check reads the registrar every 30 frames and at least every 0.25 s | N5b `UCGrantSubsystem.cpp` (`uc.Grants.RenewMarginTicks`, `HeldCheckSeconds`), `uc-rules/src/grants.rs` (`Action::Renew`) | Seated play for hours, pilot disconnect during descent (a stalled client loses its seat 5–10 s later), pad and fleet holds while a ship is out, a lift held while it moves | **adopt for Phases 1–2**: no refused renewal across the N5b runs; the 0.25 s floor fixed lease loss at ≈ 9 fps |
| Walking samples 20 Hz (every 3 registrar ticks) on the pose epoch; door states read back at 10 Hz | N5b `UCGrantSubsystem.cpp` (`uc.Grants.PoseEveryTicks`) | Uplink budget, registrar retention (it keeps every admission for its lifetime) | **defer → Phase 1**: re-set by the Rust capsule motor package, with registrar retention |
| Registrar delivery delay in ticks, minimum one seal even for zero delay. Shared pending capacity 128 (N1 queue bound) | New N5a test transport, `ucsim/src/registrar.rs` | Vary delay and contention across PIE sessions | **adopt for tests**; the test transport is replaced by `persistd` in Phase 2 |
| ≤ 1 Mbit/s uplink per player | Orrery P1 criterion | Minimum player connection | owner: decided before Phase 2 brings in outside players (§8) |
| Mesh ≤ 8, interest mesh ≤ 32, field host above | Orrery D6 | Crowd cap per hub | owner: crowd cap 32, then 128, raised only by measurement (§8) |
| 4 hot entities, 10 diff records/s per player, 260 B | `orrery:docs/09-services-and-ops.md:317` | Replaced by the 5 s checkpoint model | replaced |
| 4 vCPU per hot cell | `orrery:docs/09-services-and-ops.md:168` | Hub hosts relay instead of simulate | replaced |
| Witness set K = 3, ≥ 5 non-party peers | Orrery D28 | Sparse space; sampled server replay | **defer → Phase 3**: witnessing runs in shadow there |
| Regolith / Skirmish craft rules | `orrery_games` | Not UnrealCitizen flight | rejected |
| Root grid 0 (`u32`), persistent ID and absolute tick (`u64`) | `orrery_protocol/src/{grid,persist}.rs` | Frame ancestry and ID range | **adopt**: Replay gate |
| Rules version `u32` plus 32-byte digest, 32-byte universe seed | `orrery_protocol/src/verifiable.rs` | Rules/content negotiation and replay compatibility | **adopt**: incompatible versions and digests refused before play (Replay, Contact) |
| Nearest quantum, ties away from zero; integer tick interval 16,666,666 ns | `orrery_core/src/{quantize,executor}.rs` | Contact precision and measured scheduler drift | **adopt**: Replay gate; drift measured in N1b |
| ChaCha8 seeded by 32-byte keyed BLAKE3 of 8-byte entity and 8-byte tick (little-endian); 32-byte canonical BLAKE3 state hash | `orrery_core/src/{rng,ruleset}.rs` | Windows/Linux replay gate | **adopt**: Replay gate |
| `overflow-checks = false` for canonical crates in dev and release (inherited by test and bench) | ADR 0043 (f)(1–2) | The behaviour probe in uc-core must wrap in both profiles. The toy declares overflow noncanonical. | adopted for N2 |

**Values introduced by UnrealCitizen packages.** The table above holds Orrery's values and the Phase 0 choices made
beside them, in the four columns of the exit review. The table below holds what the packages since have introduced,
in five columns: the value's name, its setting, where it is defined (the brief's section and the code), the evidence
and the status. A package adds its rows beside its own earlier rows. A literal `|` inside a cell is written `\|`.

**Status** names a provenance and, where one has been decided, a disposition.
- *Provenance:* **sourced** (read from the game's data or its client, with the citation); **declared** (our choice;
  "declared interpretation" where it reads a sourced value); **established** (shown by the evidence of the package
  named); **owner** (an owner decision); **provisional** (entered under the general acceptance above).
- *Disposition:* **adopt** (also written "adopted for" the package or gate that relies on it), **adopt for Phase n**
  or **adopt for tests**; **defer → Phase n**; **replaced** (by the row named); **rejected**. **Re-registered** by or
  from a package means that package's row now states the value. A row that gives a provenance alone has no recorded
  disposition: the owner has signed none. *Accepted by the owner, 2026-12-04*: such a row gets its disposition at
  its phase's exit review, as the Phase 0 values did.
- *A declared row's trigger and consequence* (when the choice starts to matter, and what then happens) are in its
  brief's "What stays Declared" table: WP-F5 §12, WP-F6 §14, WP-F7 §20, WP-F8 §12. The Where column names the brief.
  The declared rows of WP-F1 to WP-F4 predate those tables: WP-F3 §5 and WP-F4 §6 "Known limitations" state the
  consequences in prose, and a trigger is not written for each.

| Value | Setting | Where (brief, code) | Evidence | Status |
| --- | --- | --- | --- | --- |
| Session buffers (WP-N1) | at most 128 queued **caller** commands (`UC_QUEUE_CAPACITY`; the host's system commands, the registrar's transitions, are queued beside them and not counted against it, so the combined queue can be larger: 64 transitions and 128 caller commands in one tick are tested), a publication history of 32 (`UC_HISTORY_CAPACITY`), a live thrust sample valid for 100 ms on the session clock (`UC_INPUT_LIFETIME_NS`) | WP-N1, `ucsim/src/records.rs`, `ucsim/src/{host,session}.rs` | the stale-input tests (`ucsim/src/panic_tests.rs`), the system-command queue test (`ucsim/src/quantum_tests.rs`); the history bound is not measured against the game | **declared**; no disposition recorded |
| Simulation pack geometry (WP-N6a) | the 1 mm lattice, `i32` per axis (±2,147 km per frame); pose bases in parts per million | N6a `uc-pack` (the position lattice above, applied to collision vertices and poses) | N6b Contact gate: rounding moves a face ≤ 0.87 mm, which is inside the gate's 2 mm tolerance at the C2 and hangar scale (`viewer/verification/WP-N6.md`). Gear contact agreed on the C2 and the pad. | **adopt**: Contact gate; per-frame range covers a ship, a station and a landing area, planets are frames of their own |
| Contact gate tolerances | 2 mm on contact separation, hit-object radius and the boundary band; normal max(5°, atan(1.73 mm / h)) for a face of smallest altitude h | N6b `uc-conformance/src/gate.rs`, derived from the lattice above | Verification only, not a game rule. Registered before the first run. The boundary rule was widened once, declared in the record, to cover object-level grazes (a 1 mm band); after review every boundary case needs a witness that reproduces Unreal's contact. | adopted for the gate (N6b) |
| Simulation pack `flight` section (WP-F2) | storage units mm/s, mm/s², µdeg/s, µdeg/s², grams, millinewtons, mm, parts per million, µs and millionths of an SCU; round half away from zero from the record value widened to f64; vectors in the pack frame (record `(x, y, z)` → `(y, x, z)`) | WP-F2 `uc-pack/src/flight.rs`, `scviewer-core/src/flight_data.rs` (new, not Orrery) | The archive test reproduces every N3 §1–2 witness at its printed precision (`viewer/verification/WP-F2.md`); a storage format, not a lattice: the rules quantize as their own rows say | **adopt** (WP-F2, 2026-11-30) |
| Identifier and counter widths (WP-F1) | Frame ids `u32`, persistent ids `u64`, generations `u32`, membership and frame epochs `u64`; every counter checked, never wrapping (a denied operation instead) | WP-F1 `uc-rules/src/registry.rs`, `world.rs` (new, not Orrery) | The registry corpus and the exhaustion tests (`viewer/verification/WP-F1.md`) | **adopt** (WP-F1) |
| Session limits | 65,536 live entities, frame depth 16, 1,048,576 identity slots (distinct ids ever created), 1,048,576 lanes, 65,536 content frames; they bound memory, checkpoints (a published byte ceiling), publications and reframe arithmetic | WP-F1 `uc-rules/src/registry.rs` `limits` (new) | Churn past the live limit, each limit's boundary, restore at the limits; to be re-measured with the interest mesh | **provisional** (WP-F1) → Phase 3; `persistd` replaces session-lifetime tombstones in Phase 2 |
| ~~Exact positions~~ (WP-F1) | ~~sixtieths of a millimetre per axis~~ (replaced by WP-F4's motion lattice, next row) | WP-F1 `uc-rules/src/position.rs` (new; replaces the toy's signed remainder) | Hand-computed frame changes in the corpus (boarding a moving ship, nested ships, crossings while the parent moves) | **adopt** (WP-F1) |
| Minted ids (WP-F1) | a cursor from 1 in one id space with requested ids (the game's full-width hashed ids among them), skipping live and tombstoned ids | WP-F1 `uc-rules/src/world.rs` (new) | Corpus `identity` case; a high requested id beside a cursor at 1 | **adopt for Phase 1**; Phase 2's `persistd` mints cluster ids |
| Command payload (WP-F1) | 96 bytes (`UcCommand` 176); a command that needs more is a new ABI major | WP-F1 `ucsim/src/records.rs` (new) | F4's demand and F6's quantum orders must fit; layout asserts in Rust and C | **adopt** (WP-F1) |
| Motion lattice | acceleration 1 µm/s², velocity 1/60 µm/s (v-unit, `i64`), position 1/3,600 µm (s-unit, `i128`), admitted exactly where the published millimetre fits an `i64`; integer acceleration is exact at the 60 Hz tick | WP-F4 `uc-rules/src/position.rs` (new; replaces the 1 mm/s velocity lattice and F1's sixtieths) | Docking creep at 1 mm/s while yawed 30° (unrepresentable on the 1 mm/s lattice, error up to 0.5 mm per second); measured 0.00007 mm worst over 10 minutes against a 0.026 mm budget | **adopt** (WP-F4) |
| Orientation | an `i32` quaternion `(x, y, z, w)` scaled by 2³⁰, canonical sign, unit within 2⁶⁰ ± 2³⁴; angular velocity 1/60 µdeg/s (w-unit), within ±2⁴⁰; angular acceleration 1 µdeg/s² | WP-F4 `uc-rules/src/flight/rotation.rs` (new) | Rotation round trips within the Euclidean recurrence; a stationary pose bit-identical for 10 minutes | **adopt** (WP-F4) |
| Rounding | every operation that rounds is in WP-F4 §2's table (half away, truncate, or floor), with its bounds; rotation matrices divided by the stored quaternion's `q·q`; the only `f64` path is orientation normalisation and integration | WP-F4 brief §2 | Determinism vectors on both targets (`check_determinism.ps1`) | **adopt** (WP-F4) |
| Parameter bounds | every speed, acceleration and angular limit at most 2⁴⁰ of its unit, summed thrust at most 2⁴⁰ mN; content outside them refused at session creation | WP-F4 `flight/envelope.rs` | Keeps targets below 2⁶⁰ and the cap's square sum below 2¹²² | **adopt** (WP-F4) |
| Flight model state slot (WP-F4) | at most 4,096 bytes per ship (`limits::MODEL_STATE_BYTES`); a longer state is refused by the decoder | WP-F4 §1 (the seam's `State`), `uc-rules/src/registry.rs` `limits`, `encoding.rs` | counted in the encoding's ceiling (`encoding::MAX_BYTES`, so in `UC_CHECKPOINT_MAX_BYTES`) | **provisional**, as the session limits (WP-F1) |
| Demand hold (WP-F4) | at most 600 ticks (the lease TTL); a demand counts as zero once expired or when its pilot tuple is no longer the ship's (an unpiloted ship brakes to rest) | WP-F4 §3 | Pilot corpus case; handoff stops the old demand at the handoff tick | **adopt** (WP-F4) |
| Rotating-link bounds (WP-F4) | ~~`\|r\| ≤ 2⁵²` s-units (about 1,250 km)~~ (replaced by WP-F5's product bound, below) and `\|Ω\| ≤ 2⁴⁰` w-units in a rotating link; the cross-term coefficient 22,358,085 at 2⁶² (radians per tick of one w-unit) | WP-F4 §2 | A reframe beyond them is denied (`rotating` corpus case); 1 m at 1 °/s gives 0.0174533 m/s | **adopt** (WP-F4) |
| Declared flight rules (WP-F4) | the boost box (no diagonal cap in boost), carried children (no inertial terms inside a ship frame), the reference model's parameters each a record field or a WP-F2 §3 declared rule | WP-F4 §4 | Data match on the synthetic section (all rows) | **adopt** (WP-F4); the contact clearance (1 mm) is PR 2's |
| World basis | the environment pack's `K` (Cry (x, y, z) → pack (y, x, z), det −1); quaternions Cry (w, x, y, z) → pack (w, −y, −x, −z) | WP-F3 §1, `scviewer-core/src/world_pack.rs` (new) | Green Glade's rotation witness; the M5 gate (Green Glade's gate pad through the world frame equals the environment writer's, exactly) | established (F2/N6); **adopt** (WP-F3) |
| World placement width | `i64` micrometres in the pack, parsed exactly from the decimal text (exponents folded, half away from zero once); exact to s-units in the rules | WP-F3 §1–2, `uc-pack/src/world.rs` | M1–M3 to the micrometre in the archive gate; Hurston 1.285 × 10¹⁶ µm out | declared; **adopt** (WP-F3) |
| Content-frame orientation | F4's `i32` quaternion at 2³⁰, canonical, never normalised on restore; reframe error per WP-F3 §6 (27.9 µm round trip at 10 km; 100 round trips within 2.80 mm) | WP-F3 §6, `uc-rules/src/content.rs` | Exact and 256-bit oracles, round-trip and drift bounds | declared; **adopt** (WP-F3) |
| Hurston rotation | `fRotationSpeed` as hours per revolution (2.48000002 → 8,928,000 ms); phase 0 µdeg at tick 0 | WP-F3 §5.1; `StarCitizen.exe 4.10.201.48085 sub_1406878d0` (the ALE field's own description) | Degrees per second (a 145 s period) rejected; the runtime epoch was not traced | unit **sourced**; epoch **declared** |
| Atmospheric pressure unit | atmospheres on the f32 bits (0.8999999761581421 → 91,192 Pa) | WP-F3 §5.2 | Room states use 1.0 for habitable (rules out Pa, kPa); bar is 1.3 % away and indistinguishable | **sourced** (WP-F5 §4.2: the client converts the template's pressure as atmospheres, `StarCitizen.exe 4.10.201.48085 sub_143e71390`) |
| Gravity outside grids | zero, by the frame-membership walk (`gravity_source`); amended by WP-F5 §3.1 (the client's grid rule, below) | WP-F3 §5.3 | Green Glade's exterior has no grid, L1 inherits a zero vector, star and system have none; the engine's field outside grids is unknown | **declared** |
| Lorville quantum marker | the city container's pivot | WP-F3 §5.4 | No marker or map reference in any of `lorville.socpak`'s 5,191 members | **declared** |
| Interior placement links | city ← `lorville_sp_ext` ← gateway -000 ← interior `[Sourced, Sourced, Declared]`; station ← gateway `_005` ← interior `[Sourced, Declared]`; the join is the declared identity | WP-F3 §4 and amendments | No join transform exists in the gateway class, interior record or instance manifests | sourced placements, **declared** join; **owner question**: which gateway (Lorville has three XL top gateways, Green Glade six size-5 ones; pinned in the route pending the choice) |
| Terrain projection and scale | N7's containing-texel projection; raw ALE `fNegativeOffsetWorld` and `fScaleH` (Hurston 0.25, 4096) | WP-F3 §3 | N7's controls reproduced through the section (PR 2): r 0.9631 / 0.9793, RMS 219.09 / 145.91 m | declared interpretation (inferred by N7) |
| Terrain map | the material's `TexSlot8` texture, shipped as the `.dds` at its stem, one 16-bit red plane (Hurston 1024 × 1024) | WP-F3 PR 2 | N7's slot finding; the controls above | sourced map, declared slot meaning |
| Terrain raster caps (WP-F3 PR 2) | each side 1 to 65,536 samples, at most 2²⁶ samples in all (128 MiB); a larger map refuses the section | `uc-pack/src/terrain.rs` (`MAX_SIDE`, `MAX_SAMPLES`) | Hurston's map is 1,024 × 1,024 (the row above) | **declared**; no disposition recorded |
| Body gravity and decay units | m/s² and m on the raw ALE text (decay *starts* at that altitude, `sub_140639170`) | WP-F3 §2, amendments | N7: inferred | **sourced** (WP-F5 §3.2: the client's body law, `StarCitizen.exe 4.10.201.48085 sub_142713e00`, `sub_14667f2f0`, `sub_14665de20`, `class_148c4ab80__vf5`) until verified |
| Frame kinds | `StarMapObjectType` record GUID → kind (Star, Planet → body, LandingZone → city); L1 a lagrange point and Green Glade a station by the route | WP-F3 §2, `game/Config/World/phase1-route.json` | A mapped type contradicting the route is an extraction error | star, Hurston, Lorville **sourced**; L1, Green Glade **declared** |
| Body spin | `q(t) = q_epoch ⊗ spin(+Z, −θ(t))`, `θ = 2π (1,000 t mod 60P) ÷ 60P`; one turn per `fRotationSpeed` real hours about the frame's own +Z; a function of content and tick (no state, no checkpoint field) | WP-F5 §2.1–2.2, `uc-rules/src/environment.rs` (new) | The pad returns bit-identical after 535,680 ticks; a quarter turn is −90° about pack +Z; the Cry quaternion maps to `spin(+Z, −θ)` | **sourced**: law, axis and sense `StarCitizen.exe 4.10.201.48085 sub_14270b070`, rate `class_1483bd990__vf252`; `−θ` in the pack basis by the reflection |
| Spin tick | the state published as tick `k` uses `q(k)`; tick `k`'s stages 1–5 read `q(k − 1)`, stage 6 `q(k)` | WP-F5 §2.4, from the host's convention (`ucsim/src/host.rs`) | A command reframe at tick `k` reads `q(k − 1)`; a crossing composes with the published `q(k)`; restore around a crossing replays equally | **declared** |
| Spin epoch | phase 0 at tick 0; a nonzero stored phase refused | WP-F5 §2.2 | The client keeps no phase; a 1 µdeg phase is refused at session creation | **declared** |
| Spin axis | the body frame's local +Z; the manifest's `planetAxis` must agree | WP-F5 §2.1 | A body whose `spin_axis` is not (0, 0, 10⁶) is refused | **sourced** (`sub_14270b070`); the agreement check **declared** |
| Carried in body frames | no centrifugal or Coriolis terms inside a body frame | WP-F5 §2.3 | Hurston: `Ω²R` = 0.495 m/s² (5 % of g) and `2Ωv` = 0.28 m/s² at 200 m/s left out | **declared** |
| Rotating-link bound | `‖Ω‖ ≤ 2⁴⁰` and `max \|Ωᵢ\| · max \|dᵢ\| ≤ 2⁹²` (replaces F4's `‖d‖ ≤ 2⁵²`), one exact `u128` product; body links are rotating links | WP-F5 §2.4, `uc-rules/src/world.rs` | Every link F4 admitted stays admitted; 2⁹² admitted and 2⁹² + 1 refused; the `rotating` corpus case keeps its denial 1,000,000 km out | **declared** (re-registered from WP-F4) |
| Body admission | every body grid a sphere ≤ 2⁴⁸ µm (box, `WholeFrame` and larger spheres refused); authored grid gravity ≤ 2³⁰ µm/s² per component; `max \|Ωᵢ\| · D_b ≤ 2⁹²` with `D_b = 3,600 (r + h) + ⌈ε⌉ + 2⁶⁴` (`⌈ε⌉` the exact ceiling of `ε = 3 · 2⁻³¹ · 3,600 (r + h) + √3/2`, by an integer remainder comparison); sibling body grids disjoint by `2h`; a nested body grid inside its parent's (`\|c\| + r + h ≤ r_P`); `\|g₀\| ≤ 2³⁰` µm/s²; checked `R + decay`, `R + height`; `R_out ≤ 2⁴⁸` µm and within the body grid; atmosphere height > 0 | WP-F5 §2.4, §3.1, §3.2, `uc-rules/src/content.rs`, `environment.rs` | Each refused at session creation (tests at each edge) | **declared** |
| Grid crossings | stage 6, by end position; entry inside the closed sphere, exit beyond `r + 1 m`; repeated to a fixed point (at most 16 exits, then at most 16 entries), stopping at the first refused step; bodies only | WP-F5 §2.5 | Crossing corpus; 18 crossings in one tick; every refusal path tested | **declared** |
| Endpoint sampling | a chord through a grid within one tick is not a crossing (no membership change, no reframe, no gravity inside) | WP-F5 §2.5 | Amends WP-F0's F5 acceptance | **declared** policy |
| Gravity, the grid rule | a grid's own nonzero, non-inheriting gravity overrides; otherwise the parent's, rotated in; never added | WP-F5 §3.1 (amends WP-F3 §5.3 rows 4–5) | No route grid changes outcome (L1 inherits a zero vector; the hangars hold −9.81 m/s² without inheriting) | **sourced** (`StarCitizen.exe 4.10.201.48085 class_148c51ff8__vf121`, `class_148c4d120__vf3`) |
| Gravity, the body grid's rows | the body law inside the grid within `R_out`; beyond it, the parent's; zero past the root | WP-F5 §3.1 | On the route the parent (the star) has none, so zero either way | **declared** |
| Body gravity law | full `fGravity` to `r₁ = min(R + decay altitude, R + 1,000 AtmoHeight)`, then `((R_out − r) ÷ (R_out − r₁))²` to zero at `R_out`; falloff on; integer form rows F5-1 to F5-3 | WP-F5 §3.2, `uc-rules/src/environment.rs` | Hurston: 9.81 m/s² to 10 km up, 1.802 m/s² at 1,050 km, zero from 1,080 km; an exact rational oracle at each edge; the thin shell | **sourced** (`sub_142713e00`, `sub_14667f2f0`, `sub_14665de20`, `class_148c4ab80__vf5`; falloff default `sub_1426ec3f0`) |
| Body gravity, the near-centre test | omitted | WP-F5 §3.2 | Matters only within about √R_out m of the centre (1,039 m for Hurston, 999 km below the terrain) | **declared** |
| Atmosphere membership | the nearest body ancestor's, through grids and interiors; no body ancestor is vacuum; outside `R_out` (per axis first) vacuum | WP-F5 §4.1, §4.2 step 1 | Positions at 2⁸⁰ s-units, one s-unit beyond, off-axis, and in a far carrier give the vacuum on both targets | **declared** |
| Atmosphere admission (checked from PR 1; the density law, PR 2, in the next row) | airless when the pressure raw is 0; `Atmospheres` on `F32`, `10⁻⁴ < p₀ ≤ 1,000` atm, `1 ≤ T_base ≤ 10,000` K, the height a decimal, `t` within `[0, 1]`; `H` and `ρ₀` once per body in binary64; density ≤ 2⁴⁰ mg/m³ at the datum | WP-F5 §4.2, §4.5 | The pressure floor's adjacent f32s, 1 K, `Bar` and `Pascals`, `t` at the smallest float, 1 and beyond; 1,000 atm at 1 K with `t` 0 and 0.5; Hurston `ρ₀` 983,072 mg/m³ and `H` 8,786.40 m | **declared** |
| Atmosphere top pressure | 10⁻⁴ atm, where the atmosphere ends (`H = top ÷ ln(p₀ ÷ 10⁻⁴)`) | WP-F5 §4.2, `uc-rules/src/environment.rs` `TOP_PRESSURE_ATM` | The pressure floor at admission (`p₀ > 10⁻⁴` atm); Hurston `H` 8,786.40 m | **sourced** (client engine constant, `StarCitizen.exe 4.10.201.48085 sub_142674580`) |
| Pascals per atmosphere | 101,325 (the pressure conversion, and `ρ₀ = p₀ · 101,325 ÷ (R_specific · T_base)`) | WP-F5 §4.2, `uc-rules/src/environment.rs` `PA_PER_ATM` | Hurston `si` 91,192 Pa unchanged; `ρ₀` 983,072 mg/m³ | **sourced** (client engine constant, `StarCitizen.exe 4.10.201.48085 sub_143e71390`) |
| Specific gas constant of air | 287.058 J/(kg·K) (`ρ₀`'s denominator) | WP-F5 §4.2, `uc-rules/src/environment.rs` `GAS_CONSTANT` | Hurston `ρ₀` 983,072 mg/m³; the density bound 352,977,447,066 mg/m³ at 1,000 atm and 1 K | **sourced** (client engine constant, `StarCitizen.exe 4.10.201.48085 sub_143e71390`) |
| `PressureLinearFalloffInterpolation` | the pivot's override, else its entity class's (Hurston: 0.0 in game 4.10, 0.5 in 5.0) | WP-F5 §4.3 | The archive test reads it from `EntityClassDefinition.ProceduralEntity`; an override wins and is named | **sourced** (DataCore; read by the client's pressure factor, `StarCitizen.exe 5.0.205.51942 sub_1429d0900`) |
| Air velocity | at rest in the body frame (no wind map); carried down to the entity's parent frame from the stage-1 snapshot; a refused carry or a wind beyond `i64` is the atmospheric vacuum, gravity kept; no shielding by carriers | WP-F5 §4.4 | A carrier's velocity negated and its `Ω × r` in the wind; exactly zero through content links | **declared** |
| World schema 2 | `atmosphere_height` (km), `base_temperature` (K), `pressure_linear_falloff` (fraction, with its source); a decoded section keeps its schema | WP-F5 §4.3, `uc-pack/src/world.rs`, `scviewer-core/src/world_pack.rs` | Hurston's `80.0` km, 323.15 K and `t` = 0.5 in the archive test; schema 1 still decodes and is refused by the rules | **sourced** fields |
| Rounding | rows F5-1 to F5-12 (F5-1 to F5-6 and F5-12 with PR 1; F5-7 to F5-11, the airspeed, the aerodynamics, the U fields' ppm, the density and the curve evaluation, with PR 2) | WP-F5 §7 | The `environment` and `aero` witness lines in `check_determinism.ps1` | **declared** |
| Pressure profile and density | `p = p₀ (e + (p₀ lin − e) t)` atm to the top, `e = exp(−h ÷ H)`, `lin = 1 − h ÷ top`, `ρ = p · 101,325 ÷ (287.058 · T_base)`; `h = max(0, \|p − C\| − R − offset)` with the offset 0; the radius rounded once from the exact s-unit norm, then binary64 `exp` (`libm`) rounded once to mg/m³ (F5-10); vacuum above the top; composition and humidity unused | WP-F5 §4.2, `uc-rules/src/environment.rs` `BodyRule::density_mg` (PR 2) | Hurston 983,072 mg/m³ at the datum, 0.89080 kg/m³ at 866 m, 314,996 at 10 km, 109 at the top and 0 one µm above, against a 256-bit oracle; clamped below the datum; 352,977,447,066 at a 1,000 atm, 1 K datum; with `t` = 0.5, 933,918 at the datum | terms and density **sourced** (`sub_142674580`, `class_1483bd990__vf4_off72`, `class_1483bd990__vf254`, `sub_143e71390`; the incoming value `= p₀`, `StarCitizen.exe 5.0.205.51942 class_1488e0850__vf247`); the offset 0 and the boundary **declared** |
| Speed of sound | `√(1.4 · 287.058 · T_base)` m/s (Hurston 360.4 m/s at every altitude); not used by the reference model | WP-F5 §4.2 | Listed for a later model | **sourced** (`StarCitizen.exe 4.10.201.48085 sub_1447e7630`); the ratio of specific heats 1.4 a client engine constant |
| Aerodynamics law | `q = ½ρ\|u\|²`, `α = −atan2(u_z, u_x)`, `β = −atan2(u_y, u_x)`, `C_L = cos α cos β · baseLift + sign(α̂) P(\|α̂\|) maxPitchLift + Y(\|β̂\|) maxYawLift`, lift `C_L q · liftMultiplier`, drag `[baseDrag q + (C_L liftMultiplier)² q ÷ k² + P_d maxPitchDrag q + Y_d maxYawDrag q]₊ · dragMultiplier` against the airflow, ÷ the root mass; whole ship, from `AerodynamicsParams`; F2's aero surfaces carried and unused | WP-F5 §5.1, §5.3, `uc-rules/src/flight/aero.rs` (PR 2) | The per-step witnesses against an independent binary64 oracle bit for bit; free fall from 1 km within its predicted budget of an unquantised 256-bit trajectory (Golem 34.69 m/s at the datum after 1,836 ticks, largest error 2,803 v-units); terminal speed 34.57 m/s at the datum, 36.59 at 1 km | **sourced** (`StarCitizen.exe 4.10.201.48085 sub_1447ebed0`, `sub_1447fc6a0`, `sub_1447e7630`, `sub_1447b2cf0`); the scope change amends WP-F0 and WP-F2 |
| Aero declared parts | lift along local +Z; the Bézier evaluator (ends and knots by binary64 comparison, inside a segment an exact-sign bisection in 256-bit integers from the ppm controls, 50 steps, `B_y` in binary64 at the dyadic parameter); curve admission (whole triples, 3 to 63 points, x within ±2 × 10⁶ and y within ±10⁷ ppm, knots strictly increasing, each segment monotone: `a, c ≥ 0` and `b ≥ 0` or `b² ≤ a c`); the induced-drag guard by cancellation; the drag bracket clamped at 0; gear retracted; the root part mass; `stallSpeedModifier` unused; coefficients and multipliers in `[0, 10¹⁰]` ppm, `liftInducedDragReductionFactor` in `[1, 10¹⁰]` | WP-F5 §5.3 | The exact bisection's witnesses (a non-dyadic root gives 0 v-units where a floating tolerance gave +31; ppm controls give 0 where binary64 controls give −9); admission refusals name the ship and the curve; the Golem's, C2's and Gladius's five curves pass (LIVE 4.10.201.48085) | **declared** (each in WP-F5 §12) |
| Aero structure | linear only, no torque; compensated in the thrust box (`dv = clamp(e − g_b − a_b) + a_b`, the hold's exact test extended by `a_b`); zero in vacuum; the airflow rounded half away to mm/s and capped at 2²⁴ mm/s (F5-7); one evaluation order: each term rounded on its own, converted saturating, the drag clamped against the lattice airflow per body axis, the exact sum, saturation at ±2⁴⁰ (F5-8); drag never reverses the airflow per body axis before rotation (no parent-frame bound) | WP-F5 §5.4, `uc-rules/src/flight/reference.rs` | The Golem holds at SCM in air for 600 ticks with the aerodynamic compensation applied, and slows by exactly the excess of drag over thrust; the half-mm/s and 30° yaw cases through the integrator | **declared** (no torque agrees with the client's function) |
| U fields to ppm | the `f32` bits half away from the exact value, once per asset at session creation (F5-9) | WP-F5 §5.2, `flight/aero.rs` `ppm_of_bits` | An integer reimplementation agrees, ties included (2⁻⁷ → 7,813 ppm) | **declared** |
| Flight schema 2 | every leaf of `IFCSParams`, `AeroSurface`, `SCItemThrusterParams` and `CapacitorAssignmentInputOutputDef`, classified in `scviewer-core/src/flight_inventory.rs` (WP-F5 Appendix A, checked both ways by the archive test); new leaves as raw `f32` bits, triples in record order; `u32` counts, `u8` flags, committed enumeration codes | WP-F5 §5.2, `uc-pack/src/flight/ext.rs`, `scviewer-core/src/flight_data.rs` | The archive test over the Golem, C2 and Gladius: the inventory agrees with the record schema both ways (270, 15, 40 and 1 rows); every S1 leaf through F2's conversion and every U and C leaf bit for bit | storage units WP-F2's; layouts **sourced** (`sub_1447ff5c0`, `sub_1447fc6a0`, `sub_1447fc2b0`, `sub_1447f8030`, `sub_1447fcd20`, `sub_1447fe990`, `sub_144800730`, `sub_1447fd840`); **owner decision** 2026-12-01 |
| Carried, unused | every flight schema 2 field the reference model does not read (`stallSpeedModifier` among them), extracted and validated | WP-F5 §5.2, §5.3 | Changing one changes the section digest but no rules outcome | **owner decision** 2026-12-01 (grandfathered for a later model) |
| The substitute model's damping | `d = −(density · w) ÷ 2³⁰` per body axis, truncated, clamped between `−w` and 0 and to ±2⁴⁰; `w` the airflow the hold keeps or the tracker leaves; a hold in still air kept | WP-F5 §5.5, `uc-rules/src/flight/substitute.rs` | The tilted case (0, 2, −2) and its cycle; still-air hover holds 600 ticks | **declared** (a seam-test rule) |
| Model tags | `REF` version 2 and `SUB` version 2 (both require `(flight, 2)`) | WP-F5 §5.2 | Every tag-only corpus case equals the PR 1 run byte for byte once the tags are normalised (and the run before WP-F5 for the vacuum fixtures) | **declared** |
| Actor and interior sections (WP-F8 PR 1) | kinds 7 and 8, schema 1, pack v2's bincode, magnitudes unsigned, absolute positions `i32` mm, relative ones µm, fixed-point rungs, units of row F8-1 (a DataCore `f32` converted once from its exact value, half away from zero); single-section checks in `Section::validate`, the cross-section and owner-kind checks (extent by the resolved owner, vehicle-only parts, unique `Seat` references, the carriage AABB over both endpoints, closed vehicle grids) at merge and admission; every ship and environment requires `(interior, 1)` | WP-F8 §3, `uc-pack/src/{actor,interior}.rs`, `uc-rules/src/interior.rs`, `scviewer-core/src/{actor_data,interior_data}.rs` | uc-pack's hand-written wires and refusals, uc-rules' `tests/interior.rs`, the archive test (`tests/actor_interior.rs`) | **declared** (WP-F8 §11) |
| Admission bounds: capsule, probe, jump, speeds (WP-F8 §3.4) | radius `[150, 800]` mm, half-segment `[25, 300]` mm, leg gap field `[175, 1,200]` mm and in a bundle from 333,334 µm (the cross-section rule); spread `[125, 1,000]` mm; `jumpHeight` ≤ 1 m; gait speeds ≤ 15 m/s; inertia `[25, 60]`/s; `maxClimbAngle` `[20°, 70°]`; the slope rule `r_g sin θ tan θ ≤ g ÷ 2` and the stance clearance rule `(g + r) cos θ ≥ r + 2 mm` (Stand, Crouch), each once with `libm` | WP-F8 §3.4, `uc-pack/src/actor.rs` (`bounds`) | the Player: Stand 360/150/590 mm, Crouch 370/50/350 mm, 250 mm, 0.5 m, 7.2 m/s, 50/s, 50° (archive test) | **declared**; adopt for Phase 1 |
| Admission bounds: lifts and supports (WP-F8 §3.4) | `MaxSpeed` `[0.5, 10]` m/s, acceleration `[0.1, 5]` m/s² exactly, `EasingDistance` 0 refused by name, 2–8 stops along one axis, legs ≤ 64 m; `V_sup` 10 m/s; a support step below half the least walking leg gap | WP-F8 §3.4, `uc-pack/src/interior.rs` (`bounds`), `uc-rules/src/walk/motor.rs` (`V_SUP`) | the C2 lift 3.5 m/s, 1.2 m/s², 3 stops, 14.15 m (WP-P5) | **declared**; adopt for Phase 1 |
| Admission bounds: extents and counts (WP-F8 §3.4) | vehicle sections ±2¹⁸ mm, environment sections ±2²⁵ mm (every contact and `interior` point), triangles ≤ 2²⁰ per vehicle and ≤ 2²⁴ per environment (both endpoints) | WP-F8 §3.4, `uc-pack/src/interior.rs` for extents and `uc-rules/src/interior.rs` for triangle budgets | re-measured on the prepared packs by the archive test (WP-F8 implementation note i12): the C2 71,293 triangles and 52.6 m, the Golem 12,362 and 8.7 m, Green Glade's exterior 4,731,067 and 9,623 m; `phase1_clearance` 5,203,302 (a 104.1 MB walker index; all LIVE 5.0); counted in packs that `scviewer sim-pack` wrote from LIVE 4.10.2: the Corsair 703,745, the Reclaimer 492,797 (what a walker costs aboard them is not measured) | **declared**; adopt for Phase 1 |
| Admission bounds: sensors and doors (WP-F8 §3.4) | sensor AABB half extents `[50, 24,000]` mm (the trigger `offset ± extent`, as the runtime reads it), exit delay ≤ 120 ticks; door completion and playback ticks ≤ 7,200, playback at least completion, a seat's rig-timed actions likewise; lift `OpenWaitTime` ≤ 7,200 ticks and `QueueWaitTime` ≤ 600 ticks, `IdlingPeriod` (carried, unused) ≤ 36,000 | WP-F8 §3.4, `uc-pack/src/interior.rs` (`bounds`) | the C2's sensors 1 to 6 m, 0.5 s; the C2's longest door clips 1,000 ticks (rear ramp, front doors and ramp, hatch), `hangar_xltop_001`'s top door 3,000; the C2 lift's `IdlingPeriod` 120 s (archive test; WP-F8 implementation notes i8–i10); the Corsair lift's `OpenWaitTime` 12 s (720 ticks; read from LIVE 4.10.2) | **declared**; adopt for Phase 1 |
| Interior counts per vehicle (WP-F8 PR 1) | apertures ≤ 1,024; lifts ≤ 16, each with 2–8 stops; sensors ≤ 256; door links ≤ 1,024, chains at most 8 deep; ladders ≤ 16; per lift at most 64 call sources with at most 8 door verbs each; one more refuses the section | WP-F8 §3.4, `uc-pack/src/interior.rs` (`bounds`) | the C2 has 47 apertures and one lift of 3 stops (WP-F8 §3.4, WP-P5) | **declared**; no disposition of its own (WP-F8 §11 has no row for the counts: its "Walker admission and reserved capacity" row, which covers §3.4, is provisional → Phase 3) |
| Ladder field bounds (WP-F8 PR 1; read by Part B) | height 0.5–20 m; `animationTravelDistance` 0.1–100 rungs; the climb loop's rise 0.1–10 m and at most 2 m per rung; ladder speeds at most 100 rungs/s and accelerations (and the inertia decay rate) at most 100 rungs/s²; the fastest climb 10 m/s; sprint scales at most 2; offsets, radii and clip displacements at most 5 m; played clips 1–65,536 ticks | WP-F8 §3.4, `uc-pack/src/interior.rs` (`bounds`) | the C2's ladder is 7.25 m (WP-F8 §3.4) | **declared**; extracted and validated, unused until WP-F8 Part B |
| Leg gap and steps (WP-F8 PR 2) | the climb beyond the support's transport at most `g_s = g + 0.25 mm`; a grounded edge hit tries the step-up (rise up to `g_s`, the support-relative advance, a settle at its end and at the advance's first entry into the blocking tread `T_b`, the connected coplanar walkable tread within its own tread box; F8-21's entry by exact quotient-and-remainder comparison), accepted only onto `T_b` | WP-F8 §4.3, `uc-rules/src/walk/{motor,tread}.rs` | 589/590 mm climbed, 591 refused; the narrow tread at 12 m/s, review r17's thin rail, the split tread (`tests/walk_steps.rs`); the comparison against big integers on 10⁵ pairs | **declared** (WP-F8 §11) |
| Ground probe, walkable slope, velocity law (WP-F8 PR 2) | the probe sphere `min(spread) ÷ 2` swept from `max(f_s, f₁) + g + 1 mm` to `f₁ − g` (grounded) or `f₁`; anchored groups (10⁻⁶ in `t`, 1 µm); walkability per triangle against the full-precision `ẑ_m`; the support revalidated each tick, recorded only within `V_sup`; F8-20's fit along the slope | WP-F8 §4.3, §4.6, `walk/motor.rs` | the jump witness, landings, slopes and the support limit (`tests/walk.rs`, `tests/aboard.rs`) | **declared** (WP-F8 §11) |
| Contact rules and the solver (WP-F8 PR 2) | 1 mm skin, four slide iterations, start classes (penetrated below `r − 0.5 mm`, touching to `r + 2δ_h`, allowance down to `r − 0.25 mm`; a triangle in the plane of a face contact, normal within a sine of 10⁻⁶ and vertices within 1 µm, covered, brief note i26); one predicate `F` (each original contact in its member's frame by F4's carry, the opposing pair's `ε` = 3 s-units toward the farther wall, the limit faces, the support-plane equality within 2 units, non-lengthening `⌈\|x\|⌉ + 66`); the commit check's fallback to the last clear pose with the velocity toward the refusing triangle removed (F8-10); the carriage pinch | WP-F8 §4.5, `walk/{sweep,solve,motor}.rs` | the solver's unit cases (review r15, r20, the opposing pair), the corridor of opposing touching walls | **declared** (WP-F8 §11) |
| Locality (WP-F8 PR 2) | every walker query rejects a ship member per axis in exact `i128` before any carry, by its contact reach `ρ_c` (every vertex, both aperture endpoints, every carriage offset) or its sensor reach `ρ_s`, against the query's own swept box | WP-F8 §4.4, `aboard.rs` (`reaches`), `walk/query.rs` (`near`, `local`) | a ship at the far extreme of F4's range turned 45°: skipped, no carry refused (`tests/aboard.rs`) | **declared** (WP-F8 §11) |
| Stage 6 for walkers (WP-F8 PR 2) | F5's and F6's exclusions kept; walker crossings after every F5/F6 stage-6 step; then sensors, deferred closes and settling, the activation check and the arrival check (a ship newly in a walker's contact set that penetrates it counted once), one count per walker-tick | WP-F8 §4.1, `world.rs`, `world_walk.rs`, `world_aboard.rs` | the crossing and door tests; `walk_overlaps` per tick | **declared** (WP-F8 §11) |
| Walker relocation, frames and gravity (WP-F8 PR 2) | point velocity, `angular` 0, facing re-derived, support cleared, one checked increment; automatic crossings refused while the destination capsule fails the commit check; a ship frame's own grid gravity (amends WP-F5 §3.1), skipped past a refused exit; `Place` a relocation with a discontinuity | WP-F8 §4.10, §5, `world_walk.rs` | ship ↔ hangar crossings, `Place` and its fences (`tests/walk.rs`, `tests/aboard.rs`), the `walk-frame-switch` and `walk-place` cases | **declared** (WP-F8 §11) |
| Walker range and speed (WP-F8 PR 2) | position within ±2²² mm (4.2 km) of its frame's origin per axis (`walk::POSITION_MAX_MM`); velocity within ±100 m/s per axis (6 × 10⁹ v-units, `walk::input::VEL_MAX`); a create beyond either bound is `DENIED`; a `Place` gives no velocity (it sets it to zero) and is `DENIED` when its target feet are beyond the position bound | WP-F8 §3.4, §7.1, §9.2, `uc-rules/src/walk/{mod,input,motor}.rs` | the Golem's pad on Green Glade's exterior is 1,106 m from its origin, every other pad within 160 m (WP-F8 §3.4) | **declared**; adopt for Phase 1 (WP-F8 §11 "Admission bounds: extents and speed") |
| Walk input (WP-F8 PR 2) | `UC_WALK`'s hold 1 to 60 ticks, an elapsed timer; fenced by frame, membership and pose epoch; the move survives a crossing, the facing does not | WP-F8 §4.2, §7.2, `ucsim/src/host.rs` (admission), `uc-rules/src/walk/input.rs` | holds 0 and 61 refused at admission (`walk_admission_checks_every_range`) | **declared**; adopt (WP-F8 §11 "Walk input and commands") |
| Doors, sensors and lifts as rules (WP-F8 PR 2) | `UC_DOOR_ORDER` (24) and `UC_LIFT_CALL` (25) on the ship's lane; one recorded end per door, two clocks, deferred closes, sensors' occupancy and windows; the runtime's one-arm lift machine with binary64 ramps evaluated using the pinned `libm` and rounded to the lattice, exact cruise steps and stops (F8-13, WP-P5 §10), and the `I384` ground-contact box cast (F8-17) against an environment or a parent ship; restore checks each row and the lift's doors by phase | WP-F8 §6, `aboard.rs`, `lift.rs`, `world_aboard.rs`, `world_f8_restore.rs` | `tests/aboard.rs` (strokes, deferral, sensor window, legs, the malformed-checkpoint set), the `walk-door`, `walk-sensor`, `walk-lift`, `walk-ground-contact` cases | **declared** (WP-F8 §11) |
| Lift queue (WP-F8 PR 2) | at most 5 queued stops per lift (`aboard::QUEUE_MAX`, the runtime's `FSCLift` queue), in insertion order with source and enqueue tick; a sixth is refused; a longer queue in a checkpoint is refused | WP-F8 §6.3, `uc-rules/src/aboard.rs`, `encoding.rs` | `tests/aboard.rs`; the `walk-lift` case | **declared** (WP-F8 §11 "Lift phase machine and plan") |
| ABI v3.4, encoding 5, checkpoint v7 (WP-F8 PR 2) | commands 22, 24, 25 (23 reserved); `UcWalker` 176 B, `UcLiftState` 80 B, `UcAperture` 48 B, `UcStatus` 104 B; `UC_CAP_WALK` = 131,072, `UC_CAP_WALK_GRANTS` = 262,144 reserved; sparse ship rows; 65,536 apertures and 4,096 lifts reserved | WP-F8 §2.4, §7, `ucsim/src/{records,host}.rs` | layout asserts in Rust and `ucsim.h`, the golden bytes, the frozen corpus through `project_v4` | **declared** (WP-F8 §11) |
| Walker index (WP-F8 PR 2) | median-split BVHs per section, grid and carriage, 4–8 per leaf, at most `20 N + 32 T` bytes, outcome-neutral; the build digest a cross-target witness | WP-F8 §4.5, `uc-rules/src/broad.rs` | trees against brute force; `walk bvh` lines in `check_determinism.ps1` | **declared** (WP-F8 §11) |
| Rounding rows F8-1 to F8-13, F8-17, F8-20, F8-21 (WP-F8 PR 2) | as WP-F8 §9.1's table (F8-14–16, F8-18 reserved for Part B; F8-19 removed) | WP-F8 §9.1 | the walk witnesses (`walk casts`, `walk entries`), the `walk-*` cases on both targets | **declared** (WP-F8 §11) |
| Walker cost (WP-F8 PR 2) | 25 µs p99 per walker-tick (from the crowd cap of 32 per hub: 0.8 ms of a 16.7 ms tick) | WP-F8 §10 "Cost" | verification only | — |
| Tick cost under the session lock (holistic review, 2026-12) | measured, not budgeted, in a dev build: one `uc_step` over 1,000 idle ships at the root 1.2 ms (0.27 ms of it the state hash over a 396 KB registry) and 260 allocations; with the walk bundle's ships (lift, door, sensor) and one walker 1.4 ms and 1,460 allocations; with those ships in the walker's frame 3.5 ms and 11,300 allocations (hull contact and the walker's contact set) | `crates/ucsim/tests/cost.rs` (ignored; run on request) | verification only | — |
| Other declared walking rules (WP-F8 PR 1–2) | the rows of WP-F8 §11 that have no row of their own here: single session (no walker contact), walker stances (unarmed in Phase 1), the capsule reading, gaits and scales, the jump law, zero and tilted gravity, timers as start and duration, walker order and authority, support transport, the prepared start | WP-F8 §11 (values, provenance), §12 (trigger and consequence) | their tests in WP-F8 §10 | **declared**; dispositions as WP-F8 §11 gives them (single session and walker order: Phase 2 revisits; walker stances: pending WP-F8 owner question 2) |
| Quantum section | kind 6 schema 1, both drive profiles and every scalar leaf of `SCItemQuantumDriveParams` (`scviewer-core/src/quantum_inventory.rs`, WP-F6 Appendix A: 25 U, 31 C, 11 X rows), WP-F2's units for WP-F2's fields, raw `f32` bits for the rest, `heat` and `effects` in the record schema's declaration order; required of every ship by the ruleset (`(quantum, 1)`, beside the flight model's pairs); kind 3's `quantum` carried and unread | WP-F6 §3, `uc-pack/src/quantum.rs`, `scviewer-core/src/quantum_data.rs` | The archive test over the Golem, C2 and Gladius: the inventory agrees with the record schema both ways, the arrays' order is the schema's, F2's fields equal the flight section's through an integer reimplementation of F2's conversion, every other leaf bit for bit (the Golem's `jumpRange` `0x7f7ffffd`); a kind-3-only pack refused (`UC_INCOMPATIBLE`) | storage units WP-F2's; layout **sourced** (`StarCitizen.exe 4.10.201.48085 sub_145641070`); the move from kind 3 **declared** (amends WP-F0, WP-F1) |
| Converted-field ceiling (WP-F6 PR 1) | a decoded quantum field converted by the writer lies in `0 ..< 9 × 10¹⁸` (`CONVERTED_MAX`, WP-F2's writer bound); a value at or beyond it refuses the section | `uc-pack/src/quantum.rs` | `uc-pack/tests/quantum.rs` (one below accepted) | **declared**; no disposition recorded |
| World schema 3 | each destination's `on_parent_surface` (bool) with its note, the destination's `StarMapObjectType.onParentSurface` as authored; schemas 1 and 2 keep WP-F3's destination layout; the rules require schema 3 | WP-F6 §3.1, `uc-pack/src/world.rs` | Bytes written at `b3f1d64` (schemas 1 and 2, with a destination) decode exactly and re-encode byte for byte; LIVE: Lorville true, Hurston and Green Glade false | field **sourced** (DataCore); the contract **declared** (amends WP-F3) |
| Quantum admission at session creation | per profile `1 ≤ D ≤ 2⁴⁶` mm/s, `0 ≤ E ≤ D`, `1 ≤ A₁, A₂ ≤ 2⁴⁰` mm/s², `n₁(0) + n₂ ≤ 2¹⁶`, times `0 ≤ t ≤ 2³²` µs, `0 < rate_ppm ≤ 2⁴⁰` with the in-band step at `c_process` at least 1, `1 ≤ min_ppm ≤ max_ppm ≤ 2⁵⁰`, `0 ≤ θ_p ≤ θ_w ≤ 90°`, `jumpRange` positive; the `f32` leaves to ppm half away, the angles to `round(10⁶ cos(θ π ÷ 180))` (rows F6-10, F6-11); per destination `1 ≤ arrival ≤ 2⁵⁰` µm `> obstruction ≥ 0`, and `\|marker in B\| + arrival + 1 m ≤ r_B` for every body ancestor | WP-F6 §9, `uc-rules/src/quantum.rs` | Each bound at its edge and one past it (`uc-rules` `tests/quantum.rs`); the route's drives and destinations admitted | **declared** |
| 128 m interest cells (re-registered, WP-F6) | the disposition's "quantum progress along the route with explicit arrival crossings" is implemented: a route identity `(destination, F, S, A)`, progress as a per-tick integer along it, one arrival crossing evented once; the 27-cell neighbourhood stays deferred to Phase 3 | WP-F6 §6, §7, `uc-rules/src/quantum/plan.rs`, `world_quantum.rs` | The route fixture departs at 391 and arrives at 1,548 with one `QT_ARRIVED`; a ship in Transit records no sample, walk, link, carry, containment or crossing on every tick before its last (`tests/quantum_leg.rs`); the real route on both targets (`uc-bot --quantum-route`) | **adopt** |
| Quantum states and orders | Idle, Spooling, Spooled, Transit, Cooldown; Spool, Unspool, Target, ClearTarget, Engage, Abort under the pilot fence; refusal codes 1–21 tagged `(21 << 32) \| code`; generic subject outcomes before any quantum check; at most one cut per leg; the settled incarnation for the rest of its tick; after cooldown Idle, unspooled, untargeted; the stage-3q sample stored for publication, unavailable when a carry fails | WP-F6 §4, `uc-rules/src/world_quantum.rs` | Every transition and refusal with its receipt and the state unchanged (`tests/quantum_states.rs`), the corpus `quantum-states`, `quantum-batch`, `quantum-refusals` | state names **sourced** (`StarCitizen.exe 4.10.201.48085 sub_1455cd770`); our machine **declared** |
| Travel law and the plan on ticks | the five segments; `n₁ = ⌈(E_v − v₀) ÷ a₁⌉`, `n₂ = max(1, round(120 (D − E) ÷ (A₁ + A₂)))`, stage-two speeds `E_v + round(K G(j) ÷ H)` cumulatively; the law's shortest covering leg (`h`, `c`), scaled by `κ = L ÷ T` with floored cumulative positions mirrored in the second half | WP-F6 §2.2, §6.4, `quantum/plan.rs` | An independent big-integer oracle (`tests/support/plan_oracle.rs`) on Appendix B's legs and random legs: equal plans and positions, interior move errors in (−1, 1), the middle in [0, 2), acceleration errors in (−2, 2) and (−3, 3) (measured 1.934852 interior on the fixture) | law **sourced** (`sub_144dd3dd0`, `sub_144dd5950`, `sub_144db5110`, `sub_144db4f80`, `sub_144d8fb80`); the lattice form **declared** |
| Route geometry | the radius and range tests exact in 256 bits; `A` by the shifted construction within 10 s-units; `L` by the shifted root; routes shorter than 2²⁰ s-units refused; progress `pos = S + ⌊Δ travelled ÷ L⌋` with an exact remainder; transit velocity `round(Δ u ÷ L)`; the arrival point on the line, no lateral offset | WP-F6 §6.1, §6.5, `quantum/geometry.rs` | 10,000 random constructions within ε_A (largest 1.732 s-units), the attained extremes, review r2's short diagonal (`L` = 1) | line **sourced** (`sub_1455a1b50`); the rest **declared** |
| Calibration | requirement `min + round((max − min) clamp(distance ÷ jumpRange))` added in integers; progress `round(rate × cos ÷ (60 × 10⁶))` within the process angle, stall to the warning angle, reset beyond; measured in the route frame; the delay after targeting; not in an obstruction sphere; during spooling (the client's default) | WP-F6 §5.2 | The Golem calibrates in 300 ticks (302 at 5°), stalls between 5° and 8°, resets beyond; review r12's witness 10¹⁵ (`quantum` witness lines) | law **sourced** (`sub_14567c030`), the default **sourced** (`sub_145643e30`); the Engage recheck, power 1, delay and cooldown **declared** |
| Range refused, not capped | `Σ dᵢ² > ⌊(jumpRange × 3.6 × 10⁹)²⌋` from the `f32` bits, unbounded at 2⁸⁷ s-units | WP-F6 §6.1 | 3.6 × 10¹⁵ s-units admitted, + 1 refused; the 1,000 km twin refused 21 toward the planet | **declared** divergence (`sub_1455a1b50`) |
| Arrival | one frame change from `F` down to the destination's frame and on into the deepest body grid containing the point (`G`); every body grid on the path checked on the carried position; one `QT_ARRIVED` with one increment of both epochs when `G ≠ F`, none when `G = F`; exit velocity `v₀` along the route rotated down without `Ω × r`; failure (a refused reframe, a failed grid check, an exhausted epoch) is `QT_DROPPED` in `F` at `A` | WP-F6 §7.2 | Same-frame, nested moon, child grid from the star and the planet, return to the station, the root departure, the permanent and clearable refused arrivals, Astra's static rotated chain (1,050,965.6 m, dropped) (`tests/quantum_arrival.rs`) | **declared** |
| Abort | accepted while `index < h + c`, once; braking mirrors the moves made (`N_eff = 2i` or `i + h`); an `index = 0` Abort drops out in stage 1 and settles the ship for its tick; `T_abort = max(1, round(cooldown × min(u, D_v) ÷ D_v))` | WP-F6 §5.3, §6.6 | The oracle's mirror, Appendix B's drop-outs (301,683 km, 1,282,964 km; 10 Gm cuts at 6,197,289.491 and 9,996,347.060 km); the flat drive's clamp (216,000, not 216,004) | **declared** (the client's emergency state not traced; the cooldown scaling **sourced**, `sub_145651dc0`) |
| Path obstruction | destinations' obstruction spheres for the client's obstacle raycast, the irrelevant ones discarded by the true distance to the segment's box, the segment test skipped from inside a sphere, the endpoint test never; at the departure snapshot only | WP-F6 §6.2, §9 | Grazing one µm in and out, review r8's offset marker, the remote destination at 2⁶¹ + 1 µm and the diagonal one discarded | **declared** |
| Transit | no environment sample (queries answer the vacuum), gravity, aerodynamics, contact or F5 crossings; no model step; actuation zero | WP-F6 §7.3 | The spatial counters zero on every transit tick but the last; at most three 256-bit divisions in stage 4q (two speeds, one progress step) and six in the whole tick (a cut ramp leg's last tick) | **declared** |
| Rounding rows F6-1 to F6-15 (WP-F6 PR 2) | as WP-F6 §10's table | WP-F6 §10 | the quantum witnesses of `check_determinism.ps1` (`-QuantumRoute` for the real route) | **declared** |
| ABI v3.3, encoding 4, checkpoint v6 (WP-F6 PR 2) | the counter exhaustion policy, the restore policy | WP-F6 §8 | `UcQuantum` 104 bytes asserted in Rust and C; mixed coverage `UC_INVALID`; restore-equal round trips at every phase; the malformed-checkpoint set (`tests/quantum_restore.rs`) | **declared** (owner-directed policies) |
| Registrar lifetime (WP-F9 PR 1) | one per game process, created at first use and destroyed at module shutdown; request counters for its lifetime | WP-F9 §2.1, `UCSimSession.cpp` (`UCSim::ProcessRegistrar`) | the PIE teardown gates (zero users, token live) | **declared** (WP-F9 §10) |
| One bound session per game instance (WP-F9 PR 1) | legacy on the built-in content at instance start, strict from a scenario's bundle (unbound under `-UCNoGrants`, none under `-UCNoSim`); `-UCSessionMode=Legacy` a test fixture; a process-wide session epoch per open, carried by every request, step and placement reference and checked before submission | WP-F9 §2.2–§2.3, `UCSimSubsystem.cpp` | `sim-lifetime.ps1`, `UnrealCitizen.Sim.Identity.Stale` | **declared** (WP-F9 §10) |
| Incarnation handles (WP-F9 PR 1) | handles 1 … 2⁴⁰ − 1 never reissued; `UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10, `UC_SHIP_LIFT` 11, ids `(h << 24) \| index`, `index < 2²⁴`, exact rows only, zero rows valid; `ShipFlight(h)`; caps 65,536 handles and 65,536 rows per registrar (`UC_FULL`), 256 rows per registration (`UC_INVALID`); attachments strict only through `uc_create_strict_with_pack`, the legacy-to-strict switch; retirement and detach remove everything under a handle | WP-F9 §4, `uc-rules/src/grants.rs`, `ucsim/src/registrar.rs` | `uc-rules` `tests/incarnation*.rs`, `ucsim` `incarnation_tests`, the incarnation corpus on both targets | **declared** (WP-F9 §10) |
| ABI additions (WP-F9 PR 1) | `UC_CAP_INCARNATION` = 2,097,152, `UC_CAP_CONTENT` = 4,194,304, `UC_CAP_LOG` = 8,388,608 reserved (Part B); seven slots after `lane_receipt` at offsets 304–352 (`UcApi` 360 B); `UcShipResource` 24 B, `UcContentItem` 120 B; `UC_POISONED` from `uc_stop` and `uc_destroy` for a poisoned registrar | WP-F9 §7, `ucsim/src/{records,lib,content_query}.rs` | layout asserts in Rust and `ucsim.h`, the FP-mode and argument tests | **declared** (WP-F9 §10) |
| Lane classes and admission retry (WP-F9 PR 1) | the lane from the submitted header; exclusive, reconciled, latched, ordered; unknown kinds refused; `UC_LATE` retargeted after the lane's earlier commands, `UC_FULL` retried, a create unadmitted after 600 ticks fails its placement | WP-F9 §3.2, `UCLaneQueue.cpp`, `UCShipIdentity.cpp` | `UnrealCitizen.Sim.Identity.Lanes`, `.BeforeAdmission` | **declared** (WP-F9 §10; amends WP-F1 §6) |
| Admission audit, no write-back (WP-F9 PR 1) | `uc_admitted_counts` against the queue's and the arbiter's first-`UC_ACCEPTED` sets; strict door, toggle, lift and pose rules as WP-F9 §5's inventory | WP-F9 §5 | `UnrealCitizen.Sim.Identity.Audit`, the incarnation tests | **declared** (WP-F9 §10) |
| Landing section (WP-F7 PR 1) | kind 9 schema 1, a ship's `VehicleLandingGearSystem` in full (3 U, 12 C, 9 X leaves, `scviewer-core/src/landing_inventory.rs`), the spring lengths sanitised in the client's order and rounded by F2's rule, every other leaf its native type (`f32` bits, `bool`, string), null gear slots omitted and counted, joined to the vehicle section's support points by ordinal (never by bone name), both derived from one sanitised spring; every ship requires `(landing, 1)` | WP-F7 §2, `uc-pack/src/landing.rs`, `uc-rules/src/landing/section.rs`, `scviewer-core/src/landing_data.rs` | the codec's golden bytes and refusals, uc-rules' `tests/landing.rs`, the archive test (`tests/landing_data.rs`: 137 records, 520 gears, 6 springless, 1 null slot, 3 command modules; 8 springs of 4 ships moved by the sanitation, none on the route) | **declared** (WP-F7 §19 A); the sanitation **sourced** (`sub_14560ee00`, `sub_145667ff0`) |
| Gear and length caps (WP-F7 PR 1) | at most 32 gears per ship (the contact mask); `0 ≤ min ≤ target ≤ max ≤ 2²⁰` mm after the sanitation; else the bundle is refused | WP-F7 §2, `uc-rules/src/landing/section.rs` (`LENGTH_MAX_MM`) | the 137 records: at most 13 gears, every length within | **declared**; revisit for a ship with more gears or a spring beyond a kilometre |
| Content resources (WP-F7 PR 1) | pads and frame apertures of bound environment sections, ids the first eight bytes of BLAKE3 `derive_key("UnrealCitizen content resource v1")` over kind, section id and pose or aperture id; zero and colliding ids refuse the bundle; read by no tick until WP-F7 PR 2 | WP-F7 §3.1, `uc-rules/src/landing/resources.rs` | the route's ids printed and distinct (`tests/landing_real.rs`, `check_determinism.ps1 -Landing`) | **declared** (amends WP-F1) |
| Pad usability, orientation and volume (WP-F7 PR 1) | dimensions 1 to 2²⁵ mm and a basis within 2 × 10⁶ ppm² of a rotation on every Gram entry with `det > 0`; `q_pad` by Shepperd's method on the largest of the trace and the diagonal (row F7-1); volume `\|x\| ≤ dₓ/2`, `\|y\| ≤ d_y/2`, `0 ≤ z ≤ d_z`; at most 65,536 pads and 2²⁰ frame apertures per bundle; a landing area naming an unusable pad refuses the bundle | WP-F7 §3, §15, `uc-rules/src/landing/resources.rs` | the route's six pads usable; 210 frame apertures | shape **sourced** (`sub_145ed7870`); tolerance, caps and the omitted 0.01 m **declared** |
| Environment boxes, clusters and the Phase 1 cluster bounds (WP-F7 PR 1) | boxes over every triangle and both aperture endpoints (empty without triangles); clusters by the nearest body or root; depth `S = ⌈√3 · 2²⁴ ÷ 60⌉ + B_max + R_max + 5 mm + ⌈E_B⌉`; static carry charges `S_W ≤ 2²⁰` s-units over the box grown by `W = 2²² mm + R_max`; every box within ±2⁶² mm of every frame of its cluster | WP-F7 §3.3, §15, `uc-rules/src/landing/admission.rs` | `phase1_clearance` (the C2): `S` 551,525 mm, the largest `S_W` 146,134 s-units (13.9 %); `phase1_route` (the Golem): `S` 494,080 mm; Hurston's inner margin 998,988.8 m, Green Glade's exterior 1,287,035 km beyond its band | **declared** (WP-F7 §3.3, §20 A) |
| Body boundary round trip (WP-F7 PR 1) | for every body and proper ancestor, `2 · maxₓ ε(X, B) ≤ h ÷ 2` (0.5 m), exact-lattice links 0; amends WP-F5 §2.4 (a spinning grid at most about 103,000 km) | WP-F7 §3.3 (a′), `uc-rules/src/landing/admission.rs` | Hurston 2 × 17,421,469 s-units = 9.679 mm | **declared** (Phase 1 admission) |
| Landing constants defined ahead of their rules (WP-F7 PR 1) | `G_rest` 5 mm and `E_ray` 4 mm (the contact band), `V_c` 2²⁴ mm/s (the velocity clamp, the same value as WP-F5's airspeed cap `AIRSPEED_CAP_MM_S`, a separate constant) are in the code from PR 1, where they size the admission bounds above (`B_max`, the depth `S`); the rules apply them from PR 2, whose rows register them | WP-F7 §3.3, §4, §6.2, `uc-rules/src/landing/admission.rs` | — | **declared**; planned (WP-F7 PR 2's rows) |

N5a reserves zero for a vacant holder, root frame, absent secondary fence and an unseen resource epoch. An
actor starts walking at pose epoch one. Both fences advance by one per ownership or membership transition.
These are new provisional Phase 0 encoding choices. The ten-second TTL is the only adopted Orrery timing value
in N5a. The in-memory fixture has no automatic renewal.

A work package that copies Orrery code lists every constant it brings in and updates this table.
N2 copies no Orrery code or numeric constants. The corpus command values are synthetic test inputs.
N6b copies no Orrery code. The method (rules vs Unreal over a scripted query set with a millimetre control) follows spike
#1044, but none of its numbers. Its probe sizes (300/600 mm pawn capsule, 20/40 mm aperture probe, 500 mm hull probes),
its 2 m descent stroke and its 1 and 3 m descent heights are comparison inputs, not game values.

## 5. Servers

| Box | Disk | Role |
| --- | --- | --- |
| 1 | NVMe | `persistd` primary, FDB log and storage |
| 2 | NVMe | `persistd` chain follower, FDB log and storage, archive |
| 3 | NVMe | Third FDB replica, gateways, identity, active coordinator |
| 4 | — | Relay, standby coordinator, server-side verifier |
| 5 | — | Hub hosts (relay and witness), second relay |
| 6 | — | Hub hosts, overflow, admission queue |

## 6. Phases and gates

Each phase ends at a measured gate; the next is not started until it passes.

| Phase | Scope | Gate (summary) |
| --- | --- | --- |
| 0 | Feasibility: WP-N1 … WP-N7 | The six boundary gates below, the data inventory, the walking verdict, and the exit review |
| 1 | Single player on the canonical core: entity registry by persistent id, typed flight data, 6-DOF space flight, pad spawn, quantum leg, atmosphere, landing on one body | Station → quantum → land → walk out; replay hashes equal on Windows and Linux; data-matched top speeds and angular acceleration limit on the reference model (F2 R1–R3, R7), with linear accelerations and angular rates reported (R4–R6) |
| 2 | First slice: ≤ 8 peers, persistent (`ucnet` session layer, `persistd` + one FDB, identity, coordinator, relay) | Full trip on mixed NATs; kill -9 keeps acknowledged events; one winner per contested seat or pad; frame crossings committed once; claim-to-grant p95 ≤ 150 ms |
| 3 | 32 per area, interest mesh, witnessing in shadow, NPC bot swarm | 32 real-socket peers for an hour, p95 uplink ≤ 1 Mbit/s; ≥ 100 honest hours with zero false positives |
| 4 | Hubs (relay/witness host), FDB triple redundancy, 1k–3k bots | 64/128/290 per hub at ≤ 1 core and ≤ 35 Mbit/s per 64 players; lose any NVMe host with zero acknowledged losses |
| 5 | 10k per shard, enforcement on | 72 h at 10k: CPU ≤ 60 %, egress ≤ 3 Gbit/s, one box killed without data loss |

**Phase 0 gates** (from the boundary review):

| Gate | Pass condition | Owner |
| --- | --- | --- |
| 1. **Replay** | The same UnrealCitizen corpus gives identical hashes and receipts in the Win64 DLL (editor, then packaged), the Linux build and the offline bot (`uc-bot`); incompatible versions are rejected before play | WP-N2 (corpus, Linux, `uc-bot`), WP-N1 (DLL run) |
| 2. **Scheduling** | The sim keeps ticking, and the Phase 0 loopback test sender keeps its 20 Hz send cadence, through 100 and 250 ms game-thread stalls; ≤ 1 ms p99 bridge cost on the game thread. Real network sends are re-measured in Phase 2 | WP-N1 |
| 3. **Walking** | ≤ 1 cm p99 extra error against a stationary control; zero stale-epoch applications on the spike's scripted frame switch. **A documented failure is also a valid Phase 0 verdict**: it selects the Rust capsule motor, which becomes a Phase 1 work package. Slice 1 seats players while a ship is under way, so neither outcome blocks Phase 1 | WP-N4 |
| 4. **Contact** | Zero disagreements between Unreal and Linux on scripted contact outcomes for two real assets. **Passed** by N6b (C2 and the c2_hangar pad, `viewer/verification/WP-N6.md`) | WP-N6 |
| 5. **Lifetime** | Repeated PIE, travel and teardown leave no cross-session state, torn views or surviving workers; the packaged half runs when the owner asks for packaging | WP-N1 |
| 6. **Authority** | Two clients racing for a seat, a pad and a Garage retrieval give exactly one winning grant per resource and, per request, an admission receipt plus exactly one terminal outcome (granted or denied); retries return the same outcome without a second grant; all through the shared test registrar; the arbitration corpus agrees on Linux | WP-N5 |
| **Exit review** | Each provisional value in §4 has a recorded disposition (adopt, replace, defer) with its evidence, using WP-N3's data review; the owner signs off; WP-N3's station, body and ship choice is made. **Signed off 2026-11-30**: dispositions in §4, decisions in §8 | Orchestrator, owner |

**Phase 0 result (2026-11-30).** Replay, Scheduling, Contact, Lifetime and Authority pass in the editor; Walking gave the
documented failure verdict, so the Rust capsule motor is a Phase 1 work package. The packaged halves of Replay and
Lifetime pass on one packaged Development build of `c2_hangar` (owner request, 2026-11-30); packaging found three
defects (a modular-only call, rooted audio submixes at travel, loads continuing into a destroyed world), fixed in the
same close. The Shipping half of Lifetime (the DLL loads, a clean exit closes the sessions) passes on a Shipping
package of `c2_hangar` (owner request, 2026-11-30): three launches, each with the scenario running and both sessions
open with the library loaded, then closed by closing the window, exit 0 (`game/scripts/sim-lifetime-shipping.ps1`;
`viewer/verification/WP-N1.md`). Phase 0 is closed. The Phase 1 plan, its packages WP-F1 … WP-F11 and the owner
decisions it needs: `docs/work-packages/WP-F0-phase1-plan.md`.

Phase 0 working rules (owner, 2026-11-29): the Linux side runs under WSL2 (`archlinux` distribution); prep runs freely,
packaging only on the owner's request; synthetic planet data is acceptable in Phase 0. Under D23 it is the first step toward the system generator;
WP-N7 studies only Star Citizen's surface materials and ground cover, not its planets or systems.

## 7. Load testing with NPC bots

10k can be mostly NPCs for a load test if each NPC is a **headless peer** (the session layer, the flight ruleset and a
behaviour brain, no Unreal), not a server-side entity, which would test the server simulation the design avoids. Bots
need a world pack (collision, pads, frames, terrain heights, gravity), a system route graph, station and landing
corridors, an on-foot graph exported from an Unreal navmesh at prep, a flight brain that emits the same inputs a human
does, and a scenario driver. Estimate (to calibrate with 1,000 bots): ≈ 0.55 % of a core per bot, 80–110 cores with
headroom on 4–6 extra machines outside the six; ≈ 9.6 M datagrams/s total; ≈ 10 % of pairs forced through relays; plus
8–32 rendered clients and a real-NAT cohort in every test.

## 8. Owner decisions

Decided at the Phase 0 exit review (owner, 2026-11-30, accepting the recommendations as proposed):

- **Route and ships.** The Drake Golem from HUR-L1 Green Glade Station to Lorville on Hurston (authored pads and
  instanced hangars, a quantum leg of ≈ 1.29 million km to the body, atmosphere, a named landing destination). The C2
  for large-hangar clearance and the Gladius for fast local flight (WP-N3).
- **Touchdown.** Landing on Lorville's authored pads in Phase 1, with the game-derived coarse elevation map for the
  approach. Procedural metre-scale ground contact stays open as a later spike; no synthetic contact surface (WP-N7).
- **Interest cells.** The single global 128 m cell is replaced by frame-dependent interest (§4).
- **Packaging.** One packaged Development build of `c2_hangar` for the packaged halves of Replay and Lifetime.
- **Register.** The §4 dispositions as proposed.
- **Later defaults, confirmed.** Crowd cap per hub 32, then 128, raised only by measurement; invite-only until Phase 5.

Decided after the exit review:

- **Flight model (D21, 2026-11-30).** Star Citizen's flight data drives only a reference model, which verifies the
  networking core and the rules in Phase 1. A later atmospheric model of our own replaces it: no lift-free hovering
  without VTOL capability, aerodynamics from shape and mass distribution; fighters will need runways or magnetic
  slings, it may complicate the Golem, and some ships may leave the atmospheric roster. The model is replaceable behind one seam
  (`docs/work-packages/WP-F0-phase1-plan.md`, "Flight-model seam"). WP-F2's data-match reference is approved as
  provisional; how that applies to the Phase 1 gate is a working interpretation, reversible by the owner
  (WP-F0 decision 4).

- **The flight model's data and direction (2026-12-01, beside D21; `docs/work-packages/WP-F5-gravity-atmosphere.md`
  §5.2, §10).**
  - The reference model stays faithful to the client's data for now. Taking in the ship fields is confirmed: whatever
    data it needs goes into the simulation pack now, grandfathered. Flight schema 2 carries every flight-model field
    the client's model reads from the ship records, not only the aerodynamics. Fields the reference model does not use
    yet are still extracted and validated, so a later model needs no format change.
  - Our own flight model will be iterated independently, once a harness exists that can be played for feel and
    evaluated for efficiency and options in NPC fights.
  - The intended direction is a more restrictive model: less rotating on the spot, and no levitation without VTOL, to
    make air combat, ground delivery and air support more strategic.
  - The seam stays where it is, so that the later model replaces the reference model without touching the rules.

- **Phase 1 plan decisions 2, 5 and 6 (2026-11-30, as recommended; `docs/work-packages/WP-F0-phase1-plan.md`).**
  - Where the data is silent (quantum braking and stages, atmospheric density, gravity decay), declared models are
    allowed, labelled as declared in the §4 register with their source.
  - The trip departs from Green Glade's exterior pad and arrives in a Lorville top hangar whose instance N3 traced to
    its base landing area.
  - Scope cuts:
    - Hurston as the coarse mesh plus the hangar, no Lorville city geometry;
    - no quantum fuel;
    - the Gladius in the data-match tests and the flight-feel assessment (F9), the C2 in the data-match and clearance
      tests (F7); neither flies the trip.

- **Dynamic bodies: Augmented Vertex Block Descent (D22, 2026-12-02).** Bodies that move under contact and
  constraint forces are solved by AVBD (Giles, Diaz and Yuksel, *Augmented Vertex Block Descent*, ACM TOG 44(4),
  SIGGRAPH 2025): implicit Euler by per-body block descent, with an augmented-Lagrangian penalty ramp that gives hard
  constraints, stable stacking with friction, joints and large mass ratios at a small fixed iteration count.
  - **Scope:** cargo containers and their tie-downs, debris, walker pushes (the follow-up WP-F8 defers to Phase 2),
    and later ship-against-ship contact. Characters stay kinematic sweep-and-slide controllers (WP-F8); the walker
    takes part in AVBD only as a kinematic body when pushes land.
  - **Determinism:** implemented in Rust in the canonical core under the discipline of §4: binary64, a fixed iteration
    count, Gauss–Seidel in canonical entity order (graph colouring only with a deterministic order), no FMA contraction,
    no transcendental function outside a pinned implementation, the state quantised to the motion lattice every tick,
    and Windows = Linux under `scripts/check_determinism.ps1`.
  - **Source:** written from the paper. The authors’ demo (`github.com/savant117/avbd-demo3d`, MIT in its `LICENSE`;
    its source headers carry a differently worded notice) is a reference; code derived from it keeps its notice.
  - **First step:** a determinism spike (box stacks, a capsule against boxes, a hinge) before a Phase 2 package.
    Known gaps to close there: shapes beyond box–box (capsules and triangle meshes, from WP-F8’s narrow phase),
    continuous collision for fast relative motion, and contacts generated once per step.
  - **Why:** the owner knows of no better or more stable solver. WP-F8’s hand-written joint solve of moving and static
    contacts did not converge over six design-review rounds (rounds 21–26), which is the problem class AVBD solves.

Still open:

- Asset distribution, IP exposure and minimum player uplink (before Phase 2's outside players).
