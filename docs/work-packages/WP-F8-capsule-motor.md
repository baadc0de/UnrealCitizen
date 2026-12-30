# WP-F8 — The Rust capsule motor: walking aboard in the canonical core

Phase 1 (`docs/work-packages/WP-F0-phase1-plan.md`, row F8): **Part A in wave 3**, after F6; PR 3 alongside F9 and PR 4
after F9 merges (finding r32-6, aligned with F0's waves). Phase 0's Walking gate (WP-N4,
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
- **F6's numbering** (WP-F6 at `d04ee52`, the version approved for implementation, §8, §13; rounds 5–18 confirmed F8's numbering against it; F6 is fully merged: PR 1 as `32220b7` (#102) and PR 2 — ABI v3.3, checkpoint v6, encoding 4, `RULES_VERSION` 4 — as #103, so F8 Part A's prerequisite is met), and F6's
  stage exclusions (§7.3: Transit, settled), which F8 keeps (§4.1). F6 lands first and
  takes pack section kind 6, world schema 3, command 21, event codes 64–71, ABI v3.3 (`UC_CAP_QUANTUM` = 32,768,
  `UcBuffers` and `UcPublication` 136 bytes), registry encoding 4, checkpoint v6, `RULES_VERSION` 4 and
  `UC_EVENTS_PER_TICK_MAX` = 196,992. F8 takes the next free numbers: kinds **7** (`actor`) and **8** (`interior`),
  commands **22–25** (23 reserved for Part B), no events (codes from 72 stay free), **ABI v3.4** (`UC_CAP_WALK` =
  131,072; `UC_CAP_WALK_GRANTS` = 262,144 reserved for Part B — 65,536 is `UC_CAP_FP_MODE`, which the merged PR #105
  took, finding r36-a1), registry encoding **5**, checkpoint **v7** (`UCN1CP07`),
  `RULES_VERSION` **5**; F6's event bound stays as it is. F8 reads no world section field of its own, so world schema 3
  changes nothing here. If F6's numbers change before it merges, F8 takes the next free ones.
- **F6 is a prerequisite of Part A, not only its numbering** (finding r14-8): PRs 1–2 need F6 merged — its pack section
  kinds, ABI v3.3, registry encoding 4 and the frozen corpus witnesses that PR 1 runs against and PR 2's `project_v4`
  composes with F6's `project_v3` (§10). WP-F0's plan had F8 in wave 2 needing F1 only; this branch amends F8's row and
  the waves (§14): **F8 Part A in wave 3, after F6 merges**.
- **F9** for Part B only: PR 3's registrar integration (incarnation-keyed seat and flight-control resources, WP-F1 §6)
  and PR 4 (the scenario bundle in the game's session, placed ships with their identity).
  - **What F9 can consume from Part A** (so F9 need not wait for Part B): ABI v3.4 under `UC_CAP_WALK` (`UC_WALK`,
    `UC_DOOR_ORDER`, `UC_LIFT_CALL`, the walker create, `UcWalker` bytes 0–67, `UcLiftState`, `UcAperture`,
    `UcStatus`); the bundle's `actor` and `interior` sections and the prepared record's `player_start`; the
    resting-transform rule for placing ships (`uc_rules::placement::resting`, §8).
  - **PR 3 before F9 merges** uses a test catalog of F9's shape at `crates/ucsim/src/registrar_test_catalog.rs`
    (`#[cfg(test)]`; seat and flight-control rows keyed by `(ship, generation, pose)`), deleted in the PR that switches
    to F9's catalog; PR 3's registrar integration merges only on F9's keys.
  - **PR 4 needs F9 merged**: the game's session loading the scenario bundle, placed ships' identity by `Create` under
    a requested id, and the incarnation-keyed seat and flight-control resources (WP-F1 §6).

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
  apertures at their pack's initial state, without a broad phase (WP-F4 §6 left it to F7; *since:* F8's PR 2 landed first and owns `broad.rs`, §4.5).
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
| `reacquire` | `u32` | 0 or 1: set by an automatic relocation of a walker grounded at the start of that stage 6, kept through the stage's later relocations, consumed by the walker's next motor tick, cleared by `Place` (§5.2, findings r14-5, r15-7); 1 only with `grounded = 0` |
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
- **Golden encoding** (written from this specification as PR 2 enters it into `docs/04-persistent-universe.md` §3, the
  canonical encoding specification F1 §4 names; finding r21-9): a grounded walker with an input latch and a support on a
  carriage triangle, one supported on an aperture's open endpoint, a crouched airborne one, all at the last usable value
  of `discontinuity`; a ship with a deferred
  door, a sensor window, a lift-bound gate's lift target and a lift in Closing. **A golden pair** differing only in the
  opened aperture (two ships at the same tick, one with only aperture 3 opened, one with only aperture 7) encodes to
  different bytes; each restores, and a contact query through each doorway finds the restored aperture open and the
  other closed. `UC_CHECKPOINT_MAX_BYTES` is re-derived and published.
- **Restore** (offline only: `uc_restore` refuses a bound session, `ucsim/src/lib.rs:709`) validates every field and
  tag. **The PR 2 walker invariants** (finding r6-8): mode 0; `pose_epoch = 1`; `transition_seq = 0` and every Part B
  tag 0; `angular = 0`; `orientation` equal to F8-3's quaternion of `facing`; `reacquire = 1` only with `grounded = 0` (finding r14-5); velocity within ±100 m/s (6 · 10⁹ v-units) per axis; the position within ±2²² mm of its frame's origin; the
  position admitted; `content` an existing actor ordinal; stance, facing and the ranges of §7.2. `grounded = 1` exactly
  with a support; a support naming a live owner with that generation and an existing, non-degenerate, walkable triangle **of an object
  in a support layer** — `Deck` or `Hull`, never `Grid` (finding r38-a4: a `Grid` object is a membership volume that
  no probe records, §4.4, so a forged row naming a closed grid box's top face would publish a walker standing on a
  boundary with no floor; whether a `Hull` triangle was eligible depended on containment at the start of the tick
  that recorded it, which restore does not recompute, as it does not recompute the endpoint below) —
  (walkable by §4.6's full-precision `ẑ_m` comparison at `K`'s poses, the one selection and revalidation use; finding
  r33-2) **of its named endpoint**, whether or not that endpoint is in force at `K` (finding r6-2: a walker supported on an
  open ramp at stage 5 whose sensor window closes it at stage 6 is checkpointed legally; the next tick's revalidation,
  §4.3, drops the support); `endpoint = 1` only on an aperture-bound object with open triangles; a carriage triangle of
  an existing lift; `support_vel` within `V_sup`: at most **600,000,000 s-units** (166.67 mm) per axis, the limit itself (finding r11-6), and **exactly the transport wherever it is structurally known** (finding r39-a3): zero for a support in the walker's own frame's section that is not a carriage object (geometry fixed in that frame moves nothing, §4.6's exact zero), and for a carriage triangle of the walker's own ship exactly that lift's stored `disp` along its axis (the carriage only translates, so its transport over tick `K` is that displacement); a support in another member (the parent frame's geometry, another ship) keeps the per-axis limit alone, its transport depending on link motion the row does not hold. A forged `support_vel` on a static floor would otherwise walk a stationary walker on its first restored tick (27.78 mm backwards from `x = 600,000,000` under the Player's inertia). An input with `latched_at ≤ K` and `K − latched_at < hold_ticks`,
  and **fences a live execution could have produced** (finding r10-6): its `pose_epoch` equal to the walker's (a pose
  epoch change clears the latch, §2.2); its `membership` **not in the future**, `≤` the walker's membership; at
  **equal** membership its `frame` equal to the walker's frame (one membership names one frame); at an older membership
  a frame id the registry has issued (frame ids are never reused, so it is a frame the walker could have stood in). Older
  memberships are kept: the latch's body-relative move survives a crossing (§4.2), and only its absolute facing is
  fenced. So a restored latch's facing is live exactly when an uninterrupted run's would be, and can never become live
  at a later crossing (memberships only increase). The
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
none). Object, aperture and pose references are ordinals into the same id's contact section, checked **at bundle
merge and session admission**, where both sections are visible (§3.5; finding r12-7), not by the single-section
decoder.

| Part | Fields | Source |
|---|---|---|
| grid (vehicle) | gravity (µm/s², pack basis), `inherit` flag | `VehicleComponentParams.physicsGrid` (`SVehiclePhysicsGridParams`; read by the client's grid code, `sub_142785270`, `sub_142987550`). C2 (0, 0, −9.81) m/s², not inheriting |
| grid (environment; finding r3-3) | gravity, `inherit`, extent (`WholeFrame` or a box), with provenance, **exactly as the shared extractor returns them** (finding r10-5: gravity in µm/s² and a box as its integer **micrometre minimum and maximum**, `uc_pack::world::Extent::Box`, never re-encoded); **a sphere extent, which the shared extractor can return, is refused** for an environment (spherical grids are bodies', WP-F5) | the environment container's own physics grid, read by the same extractor F3's world pack uses for a kept frame's grid (`scviewer-core` `world_pack`, `manifest_grid`). Both route hangars: −9.81 m/s² along their −Z, `WholeFrame`, not inheriting (their values equal their world frames', WP-F5 §1). An environment without a grid: absent — on LIVE 4.10.2 the `c2_hangar` hangar (`hangar_xltop_001`) and the `golem_showcase` hangar (`hangar_smltop_001`) have none (implementation note i6: no walker is created there in Phase 1, §12) |
| apertures | per aperture of the contact section: **`role`** (finding r8-9): 2 `gear` — the landing-gear aperture the writer adds (`sim_pack.rs:347`), decided **first**; 1 `door` — **the runtime's own door classification** (finding r14-1; `ASCVehicle::CollectDoors`, `SCExploration.cpp:132`, Read): the aperture's clip binds a rig and either **(a) the data predicate** holds — that rig's door record (`SCItemDoorParams`) is valid and, for a **single-procedural** door (one with a transition tag), the fragment carries that **transition tag alone**, or, for a **two-clip** door, the fragment carries its open tag and a clip of the same fragment carries its close tag — or, **whenever (a) fails, a door record present or not, (b) the generic predicate** holds: the fragment carries the Mannequin `Open` tag and a clip of the **same fragment** carries `Close` (since WP-F2 a clip that is for the rig, or the game sets the time of the open clip's layer itself and the door closes by that clip in reverse: `docs/pu/simulation-pack.md`; finding r15-6: both branches exactly as `CollectDoors`, `SCExploration.cpp:139`), the data predicate evaluated **across all the rigs the clip binds** (it holds when any bound rig's valid record matches), and then **the joint stage** (finding r16-6, `SCExploration.cpp:165`): the fragment's driven joints are its procedurals' `AttachmentJoint`s, or, when it has none, the bones of the binding's tracks; the aperture is a door only if **some bound rig has one of those joints** (a correctly tagged clip whose joints exist on no bound rig makes no runtime door, so here it is `other`); this includes the root-owned doors and panels the pack writer exports as `<root>/<fragment>` (`sim_pack.rs:376`), such as **the Golem's entry door**, whose root has no `SCItemDoorParams` and which round 13's rule left `other`, frozen closed, blocking the Lorville walk-out; 3 `other` — anything else; the writer finds a root-owned door's `Open` and `Close` clips by the tag in **either** of a fragment's tag arrays, `frag_tags` or `tags`, as `CollectDoors`' `HasTag` does (`SCExploration.cpp:126`; finding r34-k10: the writer's `tagged` predicate, `sim_pack.rs:392`, read `frag_tags` only and changes in PR 1); `open_ticks`, `close_ticks` (doors' collision completion ticks; 0 otherwise); `open_play_ticks`, `close_play_ticks` (doors' playback ticks, each at least its completion tick; finding r34-k8); **`playable`** (bit 0 an open, bit 1 a close: the door call has a playable outcome on every qualifying rig; finding r34-k4, below); **`initial_locked`** (the door record's `IsLocked`, as the runtime initialises a door's lock, `SCShipLinkDoors.cpp:297`; 0 without a record; finding r34-k9; **one value over every qualifying rig**, findings r35-a7, r35-k3: the runtime initialises each rig's door from its own record, so rigs of one aperture that disagree are refused by name, the aperture and each rig with its lock in rig-id order, whatever order the rigs are enumerated in); **`origin`** (a door entity's origin, mm, pack basis; finding r7-11; zeros otherwise) | the decomposed package's clip that bakes that aperture's endpoints: **the runtime's playback time** (finding r30-6; `SCVehicle.cpp:464` composes the rate, `:643` advances it): the clip plays from frame 0 to its `LastFrame` at its frame rate times the **composed rate**, the rig's effective speed (below) times the selected fragment's own speed, and **the baked endpoints follow the same signed playback** (finding r32-2): the open endpoint is the pose at the frame where the open playback **ends** — `LastFrame` for a positive composed rate, frame 0 for a negative one (the runtime starts a negative-rate clip at `LastFrame`, `SCVehicle.cpp:156`, and ends it at 0, `:647`) — and the closed endpoint where it starts; a single-procedural door's close plays that clip reversed, so its closed endpoint is the open playback's start, and a two-clip door's `Close` clip is resolved the same way with its own sign (the writer's bake of the last keys, `sim_pack.rs:215` and `:424`, changes in PR 1 to this rule); the duration is `⌈60 × LastFrame ÷ (fps × |rate|)⌉` ticks, `rate` **the composed rate rounded as the runtime stores it** — the binary32 product of the rig's effective speed and the fragment's speed, each a binary32 as the data holds them (`F.Speed * SpeedScale`) — and the ceiling then taken exactly from that binary32 value (finding r31-5: rig speed `1 + 2⁻²³` and fragment speed `1 − 2⁻²³` compose to exactly 1 in binary32, 60 ticks for frames 0–30 at 30 fps, where the exact rational product `1 − 2⁻⁴⁶` would give 61); **the tick is this exact ceiling, not the runtime's frame advance** (finding r40-a6, Declared, §12, as for body clips, r37-a2): the runtime adds `DeltaSeconds × Fps × Speed`, evaluated in binary32, to a double playhead each frame (`SCVehicle.cpp:643`), so even at fixed `float(1/60)` frames a clip can end a frame early or late — `LastFrame` 12 at 25 fps and rate `0.9f` advances exactly 0.375 frames a frame and ends on frame 32, where the exact ceiling gives 33 — and at a variable frame rate wherever its frames fall; this is the one door rule, F8-1 and §3.3 refer to it, the same played backward from `LastFrame` to 0 for a reversed close; a composed rate of zero, which never finishes, is refused by name, and so is one that is not finite (a binary32 product that overflows, or `0 × ∞`; implementation note i17). The rig's **effective speed** — `SCItemDoorParams.DoorAnimationSpeed` (instance override, else class) when the rig has a door record and that speed is **known and positive**, else **1**: without a record, with the speed unknown, and with a zero or negative speed alike, exactly as the runtime plays it (`SCExploration.cpp:185`; finding r29-k6: round 28 refused a non-positive speed the runtime plays at 1). Open from the `Open` (or open-tag) clip and close from the `Close` (or close-tag) clip; **only a single-procedural door's reversible transition clip gives both**, played forward to open and backward to close (finding r15-6), and since WP-F2 the open clip of a door that has no close clip and whose layer the game times itself, with a record or without — **reversal is one of these two** (finding r36-k2, WP-F2): the runtime sets `bReverseClose` only from a valid door record's transition tag or from such an open clip (`ASCVehicle::CollectDoors`) and plays backward only then (`PlayDoor`), so every other door — a two-clip record door, and every generic `Open`/`Close` door without a record — plays its close-tag options **forward**, each at its own signed composed rate, from the frame nearest to its current pose (`SCVehicle.cpp:530`), and its closed endpoint and close ticks are that forward playback's, even when **one clip carries both tags**: a shared clip is classified by **the ends both signed calls reach** (finding r40-a2): the open call ends at `LastFrame` for a positive composed rate and at frame 0 for a negative one, and so does the close call by its own sign; **opposite signs** — the close returning to the frame the open playback started from — make a **reversible** shared clip, which closes like a single-procedural door (its closed endpoint the open playback's start; the reversal credit the exact playhead when the two rates also have equal magnitude, the proportional reading otherwise), the Golem's root-owned panels, fuel port and storage door and its weapon racks (open `+1`, close `−1`, measured in round 39) among them, and `−1` open with `+1` close alike; **equal signs** — both calls ending at the same frame — make an **inert** close. Such a close ends where the open playback ends: the runtime records the door closed while its pose stays open (from the open end nothing plays; from mid-stroke it finishes opening). F8 cannot give that door two closed poses (its rest pose closed, its close order's end open), so the writer marks its **close inert** (`playable` bit 1 clear, below): a close order is `DENIED` and the door stays open, which is the runtime's pose at every tick when the two rates have equal magnitude (Declared, §12: the runtime's recorded end reads closed, so its later toggles, links and sensor reopens differ; with **unequal** magnitudes a close ordered mid-stroke also finishes the stroke at the close's speed in the runtime and at the open's in F8 — a 60-frame stroke at 60 fps opened at `−1` and closed at `−2` after 30 ticks reaches the open end on tick 45 in the runtime, on tick 60 in F8; finding r41-a3). The writer's root-owned bake (`sim_pack.rs:384`, which plays a both-tag clip "backwards to close") changes in PR 1 to this rule, and the archive test prints every door's close mode (reversed transition, forward close clip, or inert shared clip); 0 without a clip. **An end without a playable outcome is inert** (finding r34-k4): when a door call finds no option on a qualifying rig, the runtime's `PlayDoor` returns before recording the target (`SCExploration.cpp:259`), the door never moves, and a lift waiting on it finds it stuck open and gives up its queue (`SCLift.cpp:446`). The `playable` bits record which ends a door can reach. A lift-bound door (gate, landing door or gateway) without both bits is refused by name (a Phase 1 contract, so no lift ever waits on an inert door); a free door keeps an unplayable end unreachable: an order for it is `DENIED`, a link to it is skipped like a refused target (§6.2), and a sensor may not bind a door without both bits (admission). `origin`: the door placement's translation, or for a door without a placement of its own the integer centre of its closed triangles' AABB (Declared), the point `SweepLiftLeg` tests against a leg's path (`SCVehicleLifts.cpp:452`, Read). **A `door` carried by a lift carriage must be one of that lift's gates** (finding r22-5, a Phase 1 contract): the stored `origin` is fixed at the rest stop, while the runtime reads the rig's current location, so a free door, landing door or gateway whose object is a carriage object is refused by name (the aperture, its object and the lift) — by the writer, and again at merge and admission from the wire's carriage objects and gates. The C2's one lift carries only its own gate; the Golem has no lift. **Timing over several rigs** (finding r22-6): when the aperture's clip binds more than one **qualifying** rig — one for which `CollectDoors` creates an interaction for this fragment (it passes the predicate above and has a driven joint, `SCExploration.cpp:159`) — each qualifying rig gives its own `open_ticks` and `close_ticks` from its own speed (its record's `DoorAnimationSpeed`, else 1); **they must all agree** after F8-1's rounding — **and so must the alternative complete outcomes on one rig** (findings r32-3, r33-4). One `PlayFragmentAt` call (`SCVehicle.cpp:408`) plays more than one clip: it gathers the playable **options** for the fragment and tag — positive weight (the runtime's binary32, implementation note i19), binding the rig, after the owner preference and alias filtering — each option a set of clips, each clip with its own fragment speed (`:464`), and a list of scopes; it draws an option by weight (`:490`), starts **every clip of that option** in catalog-index order, removes the options whose scopes conflict with it (`:549`; an empty scope list conflicts with every option, itself included) and draws again from the rest until none is left. The clips that play together are therefore a **complete outcome**: a set of options, no two conflicting, such that every other option conflicts with one of them (a maximal non-conflicting set; the draw reaches each such set in some order). For each of the rig's door calls (open; close, or the open call played backward for a reversed close) prep gives each complete outcome **a combined endpoint** and **a completion tick**, **without enumerating outcomes** (finding r34-a4: 32 disjoint scopes with two alternatives each are 64 options but 2³² outcomes). The options split into **scope components**, the connected components of the conflict relation; an outcome is one maximal non-conflicting set per component, chosen independently. Options of different components always play together, so two of them driving a common channel of the aperture's bones are refused by name (below), and each component then poses its own channels. So the outcomes agree on the endpoint exactly when, in every component, its maximal sets agree on that component's channels, and on the completion tick exactly when the largest of the components' longest completions equals the largest of their shortest, and on the playback tick likewise. Prep enumerates maximal sets **within one component only**, and refuses by name a component of more than **16 options** (Declared, a measured prep-work limit: at most 3^⌈16/3⌉ = 729 maximal sets; the archive test prints the largest component of each prepared vehicle, and one beyond 16 is reported before PR 1 merges). The combined endpoint has every clip of the outcome at the frame where its own signed playback ends (above), layered as the runtime layers them (`EvaluateClips`, by start order; an option's clips by catalog index). An outcome in which two options drive a common channel (bone and rotation or position) of the aperture's bones is refused by name, because its pose would depend on the order of the draw. The completion tick is the largest F8-1 duration among the outcome's **relevant** clips: those with a track on a bone that poses one of the aperture's objects (the bone the object is attached to, or an ancestor of it). This is Declared: a clip that moves nothing of the aperture does not hold its collision. **The playback tick** (finding r34-k8) is the largest F8-1 duration among **all** the outcome's clips: the runtime's lift waits while any playback the door call started on the rig is active (`IsRigPlaying`, `SCVehicleLifts.cpp:379`; `DoorsSettled`, `SCLift.cpp:266`), and so does its shaft check, so the playback tick, not the completion tick, decides when a door has **settled** (§6.2, §6.3). **The agreement check runs across complete outcomes only.** They must agree on the combined endpoint (the same endpoint triangles), the completion tick and the playback tick. Otherwise prep refuses the aperture, naming the rig and each outcome's options with its completion tick. A single outcome, or agreeing ones, give the endpoint and the duration. So two leaves of one doorway in disjoint scopes, at 30 and 60 ticks, are one outcome (both leaves open, 60 ticks), while two options competing for one scope at 30 and 60 ticks are two outcomes and are refused. Across rigs, a disagreement is refused by the writer by name, listing each rig with its ticks, in rig-id order so the message does not depend on enumeration order; agreeing rigs give that one value, so the wire keeps one duration per aperture. **One origin over several rigs** (finding r23-4): the runtime's shaft test visits each distinct qualifying rig and tests that rig's own location (`SweepLiftLeg`, `SCVehicleLifts.cpp:475`), so on a **vehicle with a lift** a `door` aperture whose qualifying rigs have **different** origins (integer mm, pack basis) is refused by name by the writer — the aperture and each rig with its origin, in rig-id order — since one stored `origin` cannot reproduce a departure decision when a leg's path box separates them; equal origins give that one value. On a vehicle without a lift the origin is never tested, and the least rig id's is stored. **One rig, one door, on a vehicle with a lift** (finding r36-k5, a Phase 1 contract): the runtime's shaft scan visits each **rig** once — its open state from the rig's first door interaction (`DoorForRig`), its motion from any playback on the rig (`IsRigPlaying`), its origin the rig's (`SweepLiftLeg`, `SCVehicleLifts.cpp:475–487`) — while §6.3 scans apertures; the two agree exactly when no rig qualifies for two `door` apertures. So on a vehicle with a lift, two `door` apertures with a common qualifying rig (several door fragments of one rig, as the root-owned doors and panels `<root>/<fragment>` are) are refused by name by the writer — the rig and both apertures — rather than carrying rig identity into the rules: the data needs no more. Measured on the prepared packs (a throwaway scan outside the repo): the C2, the only Phase 1 vehicle with a lift, has no root-owned door (its only root aperture is the landing gear; every door aperture is a child or interior entity's own); the Golem's seven root-owned apertures share its root rig, but the Golem has no lift; the Gladius, in no prepared scenario, is checked by the archive test, which lists every rig shared by `door` apertures per vehicle and whether that vehicle has a lift. **Three more Phase 1 contracts on what one row can represent** (round 38, each refused by name by the writer, each measured on the decomposed C2 and Golem packages with a throwaway scan outside the repo, none triggered): (1) **a reversible door's tracks end together** (finding r38-a1): the runtime samples a reversed clip's shorter tracks from the clip's end (`FSCClipSampling::TrackFrame`, `SCClipSampling.cpp:41`, `bFromEnd`), so a **reversible call** — a single-procedural door's transition, or a shared clip whose open and close calls have opposite signs (r40-a2) — whose clip has a track ending before the clip's last frame resumes, after a reversal, at the nearest frame of the reversed sampling (`SCVehicle.cpp:530`), not at F8's playhead credit — a 90-frame clip whose leaf ends at frame 60, reversed at 30, closes in 60 ticks where F8's rule gives 30; **any reversible call** — a single-procedural door, or a shared clip whose open and close calls have opposite signs, `−1` open with `+1` close included (finding r41-a2: its forward close resumes from the reverse playhead's frame by pose, so an unequal track misleads it just the same) — any of whose clip's tracks (of any bone the clip binds on a qualifying rig) ends before the clip's last key time is refused, naming the door, the clip and the track (measured: every door clip of both ships has equal track ends; the only unequal clip is the C2's `landing_gear_extend`, a gear clip, by one frame); (2) **one clip, one rate, per outcome** (finding r38-a2): `StartClip` replaces a playback by clip index and target whatever its scope (`SCVehicle.cpp:144`), so two entries of one complete outcome that start the same clip on the same rig at differing composed rates leave the playback the last draw started, and the rig's settling tick depends on the draw order; such an outcome is refused by name (the rig, the clip, both options and their rates), while equal rates are one playback (measured: no clip is listed by two options of one fragment and tag set in either ship); (2b) **one effective playback per reversible call** (finding r39-a2): the runtime draws the reversed call's outcome afresh and resumes it at the nearest frame by pose (`SCVehicle.cpp:530`), so two complete outcomes of a reversible call that agree on endpoints, ticks and track ends but reach the same pose at different frames (one at half travel by frame 30, the other by frame 45) close in different times after a reversal, while F8's credit assumes the clip that opened; so every complete outcome of a reversible call (open and close alike) must play the same clips at the same composed rates — one effective playback — else the aperture is refused by name, each outcome's options listed (measured: every door fragment and tag of the C2 and the Golem has one option per bound rig — the C2's 18 `SCItemDoor` options are each one item's own clip — so every door call there has one outcome); (2c) **independent strokes on a shared rig** (finding r40-a5): `PlayFragmentAt` freezes every playback on the rig whose scopes conflict with the options it starts (`SCVehicle.cpp:499`), so two `door` apertures of one rig whose door calls' options conflict (a shared scope, or an empty scope list) interrupt each other, which F8's independent rows do not; on any vehicle, two `door` apertures with a common qualifying rig must have pairwise non-conflicting options across all their door calls **and drive no common channel** — no clip of one aperture's door calls may drive a bone's rotation or position that a clip of the other's drives, since a door call also cancels the motion of, and unsettles, every other door whose channels its clips drive, whatever their scopes (`ClipDrivesDoor`, `SCVehicle.cpp:302`, and the cancellation at `:575`; finding r41-a1) — else refused by name (the rig, both apertures and the conflicting scopes or the shared channel) (measured: the Golem's seven root-rig apertures each have their own scope — `entry_door`, `components_front_panel`, and so on — and their door clips drive 21 channels, none shared (round 41), and the C2 has no rig with two `door` apertures); (3) **one authored start** (finding r38-a3): the runtime poses each qualifying rig from its own record's `IsOpened` (`ApplyDoorRestPoses`, `SCExploration.cpp:212`), so qualifying rigs that disagree on it are refused by name, in rig-id order, like the locks (measured: no door record of either ship is authored open). A door **without a record** that closes in reverse starts at its open clip's first keys, its closed endpoint (WP-F2); any other without a record starts at its rig's bind pose, which F8 does not bake: its initial row uses its closed endpoint (Declared, §12; the archive test prints, per such door, the largest vertex distance between its bind-pose and closed-endpoint triangles, and any above the 1 mm skin is reported before PR 1 merges — the Golem's root-owned doors and panels are the Phase 1 cases) |
| lifts (vehicle) | per entity whose class has `SCItemElevatorParams`: entity id; `MaxSpeed`, `EasingDistance`, `OpenWaitTime` (ticks, rounded up); **`QueueWaitTime`** (ticks, rounded up; the batching wait, used since round 34, finding r34-k7) **and `IdlingPeriod`** (ticks, rounded up; carried, validated, unused: the runtime's power-down is an event, finding r34-k11); the carriage's objects (whose source placement is the carriage or one of its riders, by `parent_entity_id`) and their integer AABB at the rest stop **over both aperture endpoints** of every object (an open gate that swings outward included; finding r12-7); the carriage's gate apertures; the stops in chain order (positions, pack basis) with each stop's landing-door apertures; the gateway apertures, each with the stops at which `Arrived at <n>` closes it; the rest stop; **the call sources** (finding r34-k3): per press that requests a stop of this lift — a panel row, a call button — its entity id **and its interaction** (the runtime routes and redelivers a request by both, `FSCLiftRequest{Source, Interaction}`, `RedeliverDoorLinks`, `SCVehicleLifts.cpp:425`; finding r35-a6), the stop it requests and its **door verbs**, the gateway apertures the same interaction reaches with their verbs (open, close, toggle) in delivery order, as the runtime delivers one press to the lift and to doors (`SendInteractionIn`, `SCVehicleLifts.cpp:282`) and later redelivers its opening verbs (`RedeliverDoorLinks`, `:425`); sources **ordered by entity id, then interaction** (byte order of the strings), which fixes their ordinals; two sources with the same entity and interaction are one press and cannot occur (the interaction network routes one interaction once), and two interactions of one entity requesting one stop are two sources with their own verbs; a source whose door verbs reach an aperture that is not one of this lift's gateways is refused by name (a Phase 1 contract), and a press's other lift inputs (`DoorOpen`, `DoorClose`, `CancelStop`, `OpenInnerDoor`) are not carried (§6.3) | WP-P5 §4's `interiors[].lifts[]` and `interaction_links[]`. C2 `CRUS_Hercules_Lift_Platform` (`ea08b529-…`): 3.5 m/s, 5.1 m, 4 s; three stops at container z −14.65, −7.875 (rest), −0.5; gate, two landing doors, the belly hatch as gateway, closed on arrival at 1 and 2; among the call sources the two exterior ground call buttons (`Descend`) and the inner panel's `RequestSurface` row, each requesting the ground stop and opening the belly hatch (the floor panel's Exit Ship row is not an interaction link and is not a call source; implementation note i14) (`c2-lift.ps1:83`, `:104`; the archive test prints every source with its verbs) |
| door sensors (vehicle) | per proximity sensor bound to an aperture: its box as the **enclosing ship-frame AABB** `lo`, `hi` in mm (finding r11-9, Declared: the trigger is a box `offset ± extent` in its anchor's local frame, which the runtime tests in that frame, `SCExploration.cpp:446`; F8 stores the AABB of **all eight** of its corners carried through the anchor's transform into the pack basis, `lo` rounded down and `hi` up, so it always encloses the trigger — exact for an axis-aligned trigger, larger for a rotated one; the archive test prints each sensor's rotation and how much larger its AABB is), the apertures it opens, its exit delay (ticks, rounded up) | the sensor entity's volume and `exitDelay` as DOORS-1 exports them (the trigger `offset ± extent`, as the runtime reads it, `SCImportJob.cpp`: the C2's eight triggers have half extents of 1 to 6 m, 0.5 s; implementation note i10) (Read). A sensor bound to a lift-bound aperture is carried, reported by the archive test and ignored by the rules (§6.2). **A sensor that rides a lift carriage is refused** (finding r22-5, a Phase 1 contract): the stored box is fixed in the ship frame, while the runtime reads the anchor's current transform, so a sensor owned by a carriage (its entity the carriage or one of its riders, by the carriage objects' own `parent_entity_id` rule) that opens any free aperture is refused by the writer by name — the sensor's entity id, the lift and the apertures. None exists in the prepared scenarios: the C2's eight sensors (bridge, escape pods, top deck, systems, four in the modular bay) all sit in their containers, none among the lift's riders (its inner gate and inner buttons); the Golem has none |
| door links (vehicle; finding r33-5) | per link, in source order: `source` (an aperture), `on` (the source verb that sends it: 1 open, 2 close), `target` (an aperture), `verb` (what the target is told: 1 open, 2 close, 3 toggle). This is how the C2's front hatch opens and closes the front doors and the front ramp | the source door rig's `item_port_links[] {source_slot, target_port, target_slot}` in the decomposed package (`SInteractionLinkParams.vehicleItemPortInteractionLinks`, WP-I1 §2), the data the runtime follows after the source door's own move (`ASCVehicle::PlayDoor`, `SCExploration.cpp:284`, Read). A link is kept when its `source_slot` is Open or Close and its `target_slot` is Open, Close or Toggle; a toggle source is skipped, as the runtime skips it. Its `target_port` resolves to the item mounted on that vehicle port, and that item's rig to the `door` aperture it qualifies for; a rig qualifying for more than one is refused by name. A link whose port or rig resolves to no `door` aperture (none, or a `gear` or `other` one) is dropped by the writer and listed by the archive test (where the runtime finds no door it moves nothing; the landing gear is presented by its own state, §6.2, never by a link); a stored link whose source or target is not a `door` is refused (below). The source aperture's links are those of each of its qualifying rigs, in rig-id order, each rig's in data order. **Phase 1 contracts**, each refused by name by `Section::validate` (so by the writer, at merge and at admission): a source or target that is not a `door` or that is lift-bound (a lift-bound aperture takes its target only from its lift, §6.2); a source bound to a sensor (F8 runs links on orders only, §6.2, while the runtime also runs them when a sensor opens the door; the C2's front hatch has no sensor, and the archive test reports any such source in the prepared scenarios before PR 1 merges); a cycle; a chain of more than 8 links (the runtime stops following at depth 9, `SCExploration.cpp:243`). The C2's front hatch (`Door_Ship_Exterior_CRUS_Starlifter_Door_Bottom`) sends its Open and its Close to the front doors (`hardpoint_front_door_right`, `_left`) and the front ramp (`hardpoint_front_ramp`); the archive test prints each resolved link. The Golem's links, if any, are printed likewise |
| ladders (vehicle; Part B uses them) | per ladder placement (finding r3-11): entity id; transform (origin at the bottom, axis up, facing); `height`; `autoMountable`; per end: `radiusWhenWalking`, `radiusWhenRunning`, `radiusOffset`, `approachAngle`, `facingAngle`, `remountDelay` (ticks, rounded up); `playerHorizontalOffset`, `mountClimbDistanceFromBottom`, `stopClimbDistanceFromBottom`, `stopClimbDistanceFromTop{Back,Left,Right}`, the top exits (back, left, right); `movementSpeedUpwards`, `movementSpeedDownwards`, `movementSprintUpSpeedScale`, `movementSprintDownSpeedScale`, `movementAcceleration`, `movementInertiaDecayRate` (rungs per second, per second², ratios); `userIgnoreStaticCollisions`; `animationTravelDistance` (rungs); the **climb loop's root rise over its whole length** (µm; the loop plays at speed 0 and is sampled by height, so it has no duration); per directed clip — `mount_bottom`, `mount_top`, `dismount_bottom`, and the six top dismounts `dismount_{back,left,right}_{left,right}` (exit direction × foot): its root displacement **and rotation** relative to the character root at its start (µm and quaternion, ladder basis) and its duration (§3.3's played-clip rule: `⌈60 D ÷ s⌉` ticks from the exported duration, action speed > 0; finding r36-a5) | the placement's `ladder.definition` and `ladder.motion` as `SCLadderRecords.cpp` reads them (Read); the clips as `SCLadderRuntime.cpp` selects them (Read). C2 (WP-P6 §3): 7.25 m, right exit only, `approachAngleAtTop` 0; the right dismounts rise 2.10 and 2.13 m and move 1.06 and 1.65 m sideways |
| seats (vehicle) | per `Seat` pose: its id (the seat's port), **each action's duration on its own clock** (finding r36-a5; the runtime advances each phase on its own condition, `SCSeatRuntime.cpp:890–925`, so nothing is summed): the **body-timed** Enter, Select, Deselect and Exit (their player clips by §3.3's played-clip rule; a phase ends when the body clip does; a Select or Deselect whose authored fragment plays nothing takes 1 tick, implementation note i11) and the **rig-timed** Retract and Deploy (§3.2's playback rule over the clips the seat's `SeatState` fragment plays for that tag on the seat and dashboard rigs at speed 1, `PlayRigs`, `:519`; the runtime advances Deploy when those rigs stop playing, `bRigsDone`, `:843`, never on a body clip), the **exit end at the seat attachment's initial state** (the attachment's authored transform composed with the exit clip's root displacement: µm and quaternion, pack basis) | the seat access records and clips as `SCSeatRuntime` selects them (WP-P6) (Read). Which attachment state applies during a seat's use is Part B's (open item r5-13); the prepared start (§8) uses the initial-state exit end |

### 3.3 Conversion

F8-1: a DataCore `f32` is converted from its exact value, half away from zero, once, at write time: metres → µm,
m/s → µm/s, rates and scales → ppm, degrees → µdeg. A **door's** clip duration is §3.2's single rule, never this one (finding r31-5), and so is a seat's
rig-timed action's (§3.2's seats row). A **played** ladder or seat body clip's duration is **the runtime's** (finding
r36-a5): `D` is the clip's exported `duration` — the largest position or rotation **key time** of any channel ÷ its
frame rate, a binary32, as the player clip exporter writes it (`vendor/StarBreaker`'s
`starbreaker-3d/src/character/player/clips.rs`, `sidecar`) — when it is positive, else `frame_count ÷ fps`, the
runtime's fallback (`FSCPlayerClip::Parse`, `SCPlayerAnimator.cpp:144–145`); an action at speed `s` ends on the first
tick `k` with `k ÷ 60 · s ≥ D` (the runtime's `ActionClock × Speed ≥ Duration`, `SCSeatRuntime.cpp:873`, `:890`, and
the ladder's `SCLadderRuntime.cpp:310`), so its ticks are `⌈60 D ÷ s⌉`, exact rational from the binary32 `D` and `s`,
with the action speed > 0 (the writer refuses a played ladder or seat clip at speed ≤ 0). **The tick is F8's exact rule, not the runtime's float clock** (finding r37-a2, Declared, §12): the runtime accumulates `ActionClock` in binary32 one frame at a time (`SCSeatRuntime.h:87`, `SCSeatRuntime.cpp:842`; `SCLadderRuntime.h:51`, `SCLadderRuntime.cpp:307`), so even at fixed `float(1/60)` frames its clock reads 0.999999702 s at frame 60 and 1.999998808 s at frame 120, and a one-second clip ends on frame **61** at speed 1 and **121** at speed 0.5, where F8 ends it on ticks 60 and 120; at the game's variable frame rate the runtime's end is not a function of ticks at all. F8 keeps the integer rule (exact, the same on both targets, and the clip's own length). Round 35's `keys ÷ fps` read
a **key count** as frames: a sparsely keyed track with two keys at frames 0 and 30 at 30 fps is one second of motion,
60 ticks at speed 1, where the key count gave 4. The ladder's climb
loop is not played (speed 0, sampled by height, finding r3-11): only its whole-length root rise is stored. Each stored
integer keeps its record path (as F3's `Interpreted` values do).

### 3.4 Requirements and admission (every operand of §4–§6 is bounded here)

- **Requirements.** A ship requires `(interior, 1)` besides its model's and F6's pairs; a walker requires `(actor, 1)`;
  an environment section requires its `(interior, 1)`. Checked at session creation and at `Create`. Older bundles are
  refused (`UC_INCOMPATIBLE`) and re-prepared.
- **Environment grids.** Without a world section, `environment_frames` gives each environment's content frame the
  `GridRule` of its `interior` grid (finding r3-3; amends WP-F4 §6's fallback, which had none). With a world section, a
  frame that binds an environment keeps the world section's grid, and an `interior` grid that differs from it refuses
  the bundle (both come from one extractor). **Lossless, one conversion** (finding r10-5): the `interior` grid carries
  the extractor's own values in the world section's types (gravity `[i64; 3]` µm/s², a box as `min_um`/`max_um`
  `[i64; 3]`), so the equality is a field comparison of identical extractions, and **both `GridRule`s come from one
  function** (`content.rs`'s world-grid conversion, `position::from_um` on each bound), so a worldless and a
  world-bound session contain exactly the same points. (Round 9's millimetre centre and half extents could not represent
  a box from 0 to 1 mm, whose centre is 0.5 mm.)
- **Admission: the real data plus a declared margin** (round 8). Every motion-relevant bound is what the Player, C2,
  Golem and Gladius records and the scenarios' hangars contain, times a stated margin; content outside is **refused at
  session creation by name** (the section, the field, the value and the bound) — a declared Phase 1 limit, never a
  silent cap. Each row is a register row (§11) and has an at-bound and a first-refusal test (§10 PR 1). Where the brief
  cannot read the value without the archive (door clip timings, sensors and lifts other than the C2's), PR 1's
  archive test prints it, and a value beyond its bound is reported to the coordinator before PR 2 starts, as the Golem's
  walk-out is (§5.3).

  | Bound | Admitted | Data (LIVE 4.10.2) | Margin |
  |---|---|---|---|
  | stance radius `size[0]` | `[150, 800]` mm | Stand 360, Crouch 370, Ladder 390, Seated 330 mm | ½ the least, 2 × the greatest |
  | stance half-segment `size[2]` | `[25, 300]` mm | 150, 50, 150, 150 mm | ½, 2 × |
  | leg gap `g = hc − h − r` | field `[175, 1,200]` mm (the codec's range); **in an admitted bundle `[333,334 µm, 1,200 mm]`**, the cross-section rule's floor (below) | Stand 590, Crouch 350 mm | ½, 2 × |
  | probe spread `groundTraceSpreadSizes` | `[125, 1,000]` mm each (`r_g ≥ 62.5` mm) | 250 mm | ½, 4 × |
  | `jumpHeight` | `[0, 1,000]` mm (0: no jump) | 500 mm | 2 × |
  | gait speeds | `[0, 15]` m/s | at most 7.2 m/s (Sprint) | 2 × |
  | `inertia`, `inertiaAccel` | `[25, 60]` per second | 50, 50 | ½; 60 is one tick (§4.3) |
  | `maxClimbAngle` | `[20°, 70°]` | 50° | ±20° |
  | `minFallAngle`, `minSlideAngle` (unused) | `[0, 90°]` | 50°, 75° | — |
  | lift `MaxSpeed` | `[0.5, 10]` m/s | C2 3.5 m/s | ⅐, 2.9 × |
  | lift `EasingDistance` | `≥ 1` µm (Phase 1 pack admission). WP-P5 §10 floors the easing used by the profile to 0.1 m before limiting it to the segment. | C2 5,100,000 µm | — |
  | lift pack admission ratio `MaxSpeed² ÷ (2 EasingDistance)` | `[0.1, 5]` m/s², so `EasingDistance ≥ MaxSpeed² ÷ 10` (in µm and µm/s: `≥ ⌈v² ÷ (10 · 10⁶)⌉` µm) | C2 1.2 m/s² | ⅛, 4 × |
  | lift stops; leg length | 2 to 8; `≤ 64` m | C2 3 stops; 14.15 m | 2.7 ×; 4.5 × |
  | support transport `V_sup` (any support, §4.6) | `≤ 10` m/s per axis | the C2 lift's 3.5 m/s; parked ships 0 | 2.9 × |
  | walker velocity (saturation, §4.3) | `±100` m/s per axis | sprint 7.2 m/s; a fall from the `c2_hangar` pad's 111.8 m reaches 46.8 m/s | 2 × the fall |
  | vehicle section extent (every contact and `interior` point) | `±2¹⁸` mm (262 m) of the section origin | measured: the C2 52.6 m on one axis (57.2 m radius), the Golem 8.7 m | 5 × |
  | environment section extent | `±2²⁵` mm (33.5 km) | measured: Green Glade's exterior 9,623 m on one axis (`phase1_route` env 0), Lorville's hangar 344 m, `c2_hangar`'s 224.5 m | 3.5 × |
  | contact triangles per section (both aperture endpoints counted) | vehicles `≤ 2²⁰`, environments `≤ 2²⁴` (16.8 M) | LIVE 4.10.2: Corsair 703,745, Reclaimer 492,797. LIVE 5.0 prepared packs: C2 71,293, Golem 12,362, Green Glade's exterior 4,731,067, `c2_hangar` 365,470, Lorville 256,976, the large hangar 131,604, `golem_showcase` 113,430 | 1.5 × for Corsair, 3.5 × for Green Glade |
  | walker position (`Create`, `Place`, relocation) | `±2²²` mm (4.2 km) of its frame's origin | measured: the Golem's pad on Green Glade's exterior 1,106 m from its origin; every other pad within 160 m | 3.8 × |
  | sensor AABB half extents (of the stored `lo`, `hi`, after enclosing a rotated trigger); exit delay | `[50, 24,000]` mm; `≤ 120` ticks | C2 1 to 6 m (`offset ± extent`, implementation note i10); 0.5 s (30 ticks) | 4 ×; 4 × |
  | door clip `open_ticks`, `close_ticks`, **`open_play_ticks`, `close_play_ticks`** (finding r35-a8: checked by the writer and by `Section::validate` at encode and decode, so §6.4's credits, and the elapsed `k − since` of a live unsettled row, stay within 7,200 ticks; implementation note i8) | `≤ 7,200` ticks (2 min) | the C2's rear ramp, front doors, front ramp and hatch 1,000 ticks; `hangar_xltop_001`'s top door 3,000 (archive test; implementation note i8) | 2.4 × |

  The **cross-section rule** that makes moving supports safe: every lift's largest per-tick step (`≤ MaxSpeed ÷ 60`,
  166.7 mm) and `V_sup ÷ 60` are **below half the smallest leg gap of the bundle's actors** (175 mm ≤ Crouch's 350 ÷
  2); a bundle that breaks it is refused naming the lift (or `V_sup`) and the stance; the stances are the walking ones,
  Stand and Crouch (PR 1 implementation note: since an admitted lift's `MaxSpeed` is at most 10 m/s = `V_sup`, the
  lift clause is implied by the `V_sup` clause and never binds alone; it is kept as a check). Because `V_sup ÷ 60` is fixed at
  166,666⅔ µm, this rule alone sets the **effective leg-gap floor of any admitted bundle at 333,334 µm** (the smallest
  wire value with `g ÷ 2 > 166,666⅔` µm), even with no lift (finding r19-7): the codec accepts a field down to 175 mm,
  and the bundle refusal names the cross-section rule, not the field range. So a support can never carry a deck past a
  standing capsule's bottom within one tick, and every support that crosses the feet lies within the probe's span
  (§4.6). The **slope rule** (finding r9-8): for every stance, `r_g · sin θ · tan θ ≤ g ÷ 2` at `θ = maxClimbAngle`, so
  standing on the steepest walkable slope is within half the step limit and no walkable plane the step limit accepts
  starts inside the probe (§4.6); the Player's Stand gives 114 mm ≤ 295 mm and Crouch 114 mm ≤ 175 mm. The **stance
  clearance rule** (finding r10-3): for Stand and Crouch (the stances that walk), `(g + r) · cos θ ≥ r + 2 mm` at
  `θ = maxClimbAngle`. With the feet on a walkable plane, the capsule's lower sphere is centred `g + r` above them along
  +Z, so `(g + r) cos θ` from the plane; the rule keeps the body capsule two skins clear of every plane it can stand on (and,
  at a valley between a floor and a walkable slope, of both), so standing, walking and reacquiring a slope never meet
  the support itself. The Player's Stand gives 610.6 mm ≥ 361 mm and Crouch 462.8 mm ≥ 371 mm; review r10's actor
  (r 800 mm, g 400 mm, 60°: 600 mm < 802 mm) is refused, naming the stance, although it passes the slope rule
  (187.5 mm ≤ 200 mm). **Why two skins** (finding r11-2): the body capsule, not the feet, is what collides. A walker
  falling onto a walkable plane stops where the cast puts its lower sphere — between `r` and `r + 2δ_h` from the plane,
  then backed off along the normal by at most 1 mm, and rounded by F8-9 (below a micrometre): at most `r + 1.003 mm`.
  With the margin `μ = (g + r) cos θ − r ≥ 2 mm`, the feet are then **below** the plane by at least
  `(μ − 1.003 mm) ÷ cos θ > 0.99 mm`, so the airborne ground test's crossing (`h₁ ≤ 0`, §4.6) holds with room, and the
  walker lands. With one skin, review r11's actor (r 800 mm, leg gap 535.001 mm, 53.130103° on a plane rising 4 mm per
  3 mm, `μ = 1.0006 mm`) stopped with its feet 0.000667 mm **above** the plane, was never landed and slid downhill
  under gravity; it is now refused.

  **The measured packs** (round 9: the gitignored prepared packs under `game/Content/SCPacks/`, read with the wire
  contract; the archive test re-prints them at prep). Contact triangles (rest + open endpoints), largest coordinate on
  one axis, and the walker index's memory at 20 bytes per triangle (§4.5):

  | Scenario | Pack | Section | Triangles | Largest axis | Walker index |
  |---|---|---|---|---|---|
  | `c2_hangar` | `env-0` | `hangar_xltop_001` | 361,188 + 3,018 | 224.5 m | 7.3 MB |
  | `c2_hangar`, `phase1_route` | `vehicle-0` | `CRUS_Starlifter_C2` | 65,277 + 6,016 (47 apertures, 946 grid) | 52.6 m | 1.4 MB |
  | `golem_showcase` | `env-0` | `hangar_smltop_001` | 112,012 + 786 | 77.1 m | 2.3 MB |
  | `golem_showcase`, `phase1_route` | `vehicle-1` | `DRAK_Golem` | 10,824 + 1,538 (11 apertures, 12 grid) | 8.7 m | 0.25 MB |
  | `phase1_route` | `env-0` | `rs_ext_hur-l1` (Green Glade's exterior) | 4,727,767 + 3,156 (132 apertures) | 9,623 m | 94.6 MB |
  | `phase1_route` | `env-1` | `hangar_xltop_001_lorville` | 253,658 + 3,366 | 344 m | 5.1 MB |
  | `phase1_route` | `env-2` | `hangar_lrgfrnt_001_rest_occu` | 129,198 + 2,430 | 217 m | 2.6 MB |

  LIVE 5.0 adds 1,024 pipe contact triangles and 240 ceiling contact triangles to the XL hangar. The pre-update writer produces the same 5.0 pack.

  The `phase1_clearance` bundle (the C2 and the Golem, note i29) holds 5,203,302 contact triangles on LIVE 5.0: a walker index of **104.1 MB** (`20 N + 32 T`, the archive test's computation), built once at session
  creation. The Gladius is in no prepared scenario; the archive test packs it as well (the role sweep, the independent
  `CollectDoors`, its pilot seat with an empty Select, implementation note i11).

  Every value the motor uses is unsigned on the wire where it is a magnitude (§3.6), so a negative height, radius or
  speed is unrepresentable. Further admission:
  - direction scales in `[0, 10⁶]` ppm; `groundSlopeSpeedScale` 0 (§4.2); `capsuleAxis` exactly (0, 0, 10⁶) ppm for
    Stand, Crouch and Ladder; `hc > r + h`; `airControl`, `airResistance` 0;
  - grid gravity ≤ 2³⁰ µm/s² per component (F5's bound);
  - per vehicle: ≤ 1,024 apertures (the C2 has 47); ≤ 16 lifts, stops strictly monotone along exactly one pack axis
    (no bends, Declared), `OpenWaitTime` ≤ 7,200 ticks and `QueueWaitTime` ≤ 600 ticks, `IdlingPeriod` ≤ 36,000 ticks (carried, unused; the C2's 120 s, implementation note i9), every leg's plan `N ≤ 2²⁰`
    ticks (§6.3), carriage objects valid and disjoint between lifts, an aperture bound to at most one lift; **within one
    lift the gate apertures, the landing doors of all its stops and its gateways are pairwise disjoint sets** (finding
    r7-12; the refusal names the lift, the stop and the aperture); a lift-bound aperture has the `door` role (§3.2) and both `playable` bits, and a sensor binds only doors with both (finding r34-k4); per lift at most 64 call sources, strictly ordered by (entity id, interaction) (finding r35-a6), each requesting one of its stops with at most 8 door verbs, all on its gateways (finding r34-k3);
    ≤ 256 sensors; ≤ 1,024 door links, acyclic and at most 8 deep, between free `door` apertures, none from a
    sensor-bound source (§3.2, finding r33-5; an order then sets at most the vehicle's 1,024 apertures, §6.2);
  - ladders (Part B uses them; ≤ 16 per vehicle): height in `[0.5, 20]` m (C2 7.25 m); `animationTravelDistance` in
    `[0.1, 100]` rungs; the climb loop's root rise in `[0.1, 10]` m and `ρ = rise ÷ travel` at most 2 m; speeds in
    `(0, 100]` rungs/s with climb targets ≤ 10 m/s, `movementAcceleration` and `movementInertiaDecayRate` in
    `(0, 100]` rungs/s², sprint scales in `[0, 2]`; `playerHorizontalOffset`, the radii, `radiusOffset` and every clip
    root displacement ≤ 5 m; remount delays ≤ 600 ticks; played clip durations 1 to 2¹⁶; a nonempty climb interval and
    legal mount heights. The bottom mount lands in the climb interval
    `[stopClimbDistanceFromBottom, height − max(stopClimbDistanceFromTop over the allowed exits)]`.
    The top mount lands at `height + mount_top`'s vertical displacement within `[0, height]` (the runtime's mount
    check, `FSCLadderRuntime::TryMount`);
  - seats: body-timed durations 1 to 2¹⁶, rig-timed (Retract, Deploy) 0 to 7,200 like door playback ticks (finding r36-a5); exit ends within the vehicle extent, as for the other interior positions;
  - per contact section: the triangle counts above (the broad phase's memory bound, §4.5).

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
  hold the codecs with `Section::validate` (the same checks at encode and in-memory admission) — **the checks one
  section can make alone**: lengths, tags, ranges, signs, the §3.4 bounds on its own fields, and the relations inside
  it (a lift's gates, landing doors and gateways disjoint, stops monotone, sensors and lifts not bound to non-door
  roles; door links between free `door` apertures, acyclic, at most 8 deep, none from a sensor-bound source, §3.2).
  **The cross-section checks** (finding r12-7) run where the owner is visible — `check_bundle` at
  `sim-pack-merge` and `uc_rules::content` at session admission: the `interior` section's owner resolved (a vehicle or
  environment section of the same id), its aperture count equal to that contact section's, every object, aperture and
  pose ordinal in range, carriage objects existing and disjoint between lifts, **every `door`-role aperture whose
  object is a carriage object one of that lift's gates** (finding r22-5; the carriage-owned sensor refusal is the
  writer's, since the wire carries no sensor owner), **every `Grid` object of a vehicle section closed** (PR 1
  implementation note: the membership volumes of §5.2 are ships'; an environment's grid is its `interior` grid) as the parity test quantises it
  (every undirected edge used by an even number of its triangles; refused naming the section, the object and an unpaired
  edge; §5.2, finding r27-7), and **each carriage AABB recomputed** from
  its objects' triangles over both aperture endpoints and required **equal** to the stored one (an undersized box would
  let locality, §4.4, discard a real carriage hit before the BVH query; an oversized one is refused as a writer
  error). A refusal names the section, the lift and the axis. **The owner kind, at both merge and admission**
  (finding r13-8): the payload's declared `owner` (§3.6's `u8`, 1 vehicle, 2 environment) must equal the kind of the
  section the id resolves to, and the checks that depend on the kind are re-applied **with the resolved owner** — the
  extent of every `interior` position (±2¹⁸ mm for a vehicle, ±2²⁵ mm for an environment: a door origin at
  300,000 mm is legal in an environment's `interior` and refused in a vehicle's), and the vehicle-only parts (lifts,
  sensors, ladders, seats and a grid without an extent) present only for a vehicle, an environment's grid a whole
  frame or a box (door links are vehicle-only too; finding r33-5). **Seat references resolve uniquely**: each seat row's `pose` names a pose of kind `Seat` (not a
  `Frame`, `Pad` or other pose that is merely in range), and no two seat rows name the same pose; **every `Seat` pose of the section has a seat row** (coverage, so the seat
  rows and the `Seat` poses correspond one to one), and the section's `Seat` pose ids are distinct (finding r14-2) — so the
  prepared start and F9's seat lookup find exactly one row per seat, by its full pose id.
- **Archive test** (`cargo test -p scviewer-core --test actor_interior -- --ignored`, at prep): every §3.1 value for
  `Player` (the five selected GUIDs included); the C2's grid, lift (stops, gate, landing doors, gateway, `OpenWaitTime`,
  `QueueWaitTime`, `IdlingPeriod`, carriage AABB), sensors (and any bound to a lift-bound aperture, reported), ladder
  (7.25 m, `autoMountable`, both ends' radii, `radiusOffset`, `approachAngleAtTop` 0, remount delays, right-only top
  exit, the climb loop's whole-length rise of 1.00 m with no duration, the six top dismount clips with the right exit's
  two foot variants' displacements) and seats (each exit end at the attachment's initial state); the environment grids
  of `c2_hangar`'s hangar and both route hangars (equal to the route's world frames); the Golem's and Gladius's
  interiors; each against `scviewer record` read independently; every aperture duration against its package clip;
  **every aperture's role against the runtime's classification** (findings r14-1, r16-6; both tag branches, the
  data predicate across all bound rigs, and the joint stage): an independent re-implementation of
  `CollectDoors`' rule over each package's clip catalog, for the C2, the Golem, the Gladius and every scenario hangar —
  any aperture the runtime treats as a door that F8 does not (or the reverse), the gear aperture apart, fails the test
  and is listed; **the Golem's entry door asserted `door`**, with its clip timings and origin printed; **every door
  link** of the C2 and the Golem (finding r33-5), with its source and target apertures and verbs as resolved, every
  dropped link with the reason, and every target that one order reaches by two paths (§6.2's once-per-order rule);
  **every rig's door scope components** (findings r33-4, r34-a4), with each component's options, its maximal sets'
  endpoint digest and their completion and playback ticks, and the largest component per vehicle; **every lift's
  call sources** (finding r34-k3) with their stops and door verbs, and every door's `playable` bits and
  `initial_locked` (findings r34-k4, -k9); **every door's close mode** (reversed transition, forward close clip, or an inert shared clip; finding r36-k2) and **every rig that qualifies for more than one `door` aperture**, with whether its vehicle has a lift (finding r36-k5); **every seat's six action durations** and **every ladder clip's duration** from the exported `duration` (or its fallback), with the clip each came from (finding r36-a5).
- The prepared start is PR 2's (§8), since it grounds the pose with PR 2's probe (finding r4-16).

### 3.6 Wire layout, schema 1 (findings r8-14, r9-10)

Both payloads follow **pack v2's wire contract** (`docs/pu/simulation-pack.md`, "Wire contract"): fixed-width,
little-endian bincode 1, fields concatenated in the order below with no padding, **strings and sequences prefixed by a
`u64` byte or element count**, an option a one-byte 0/1 tag, a `bool` one byte (0 or 1, any other value refused), an
enum discriminant `u32`. A GUID is 16 bytes in record order; `Interpreted` provenance (each value's record path, as
F3's) follows the numeric payload as one sequence of strings in field order. **Magnitudes are unsigned** (a negative
height, radius, speed, rate or duration cannot be encoded); signed fields are positions, displacements, directions and
gravity. **Absolute positions are `i32` millimetres**, the contact section's unit and range (Green Glade's exterior
reaches 9,623 m, beyond `i32` micrometres); displacements and sizes relative to an entity are `i32`/`u32` µm, and so is **the seat exit end** (vehicle-local,
within ±2¹⁸ mm, so it fits; the prepared start needs its sub-millimetre position, finding r15-3). Units
are otherwise those of F8-1: µm, µm/s, ppm, µdeg, ticks; mass in grams, `timeImpulseRecover` in µs. **Fractional rung
counts are fixed-point**: `animationTravelDistance` in ppm of a rung (`u32`; 2.5 rungs is 2,500,000), and every ladder
rate in ppm of rungs per second (or per second²). Decoding refuses a short or long payload, a count beyond §3.4's bounds
and every single-section admission bound of §3.4 (the same `Section::validate` at encode and at decode); the
cross-section checks are §3.5's, at merge and admission. Hand-encoded fixtures are
pinned in `uc-pack`'s tests: an actor; an interior with a **nonempty ladder** whose `autoMountable`, three exit flags and
`userIgnoreStaticCollisions` take distinct values and whose `animationTravelDistance` is 2.5 rungs; an actor whose
`jumpHeight` is `0xFFFF_FFFF` µm (refused by the 1,000 mm bound); a flag byte of 2 (refused); a payload truncated by a
byte.

**`actor` (kind 7).**

| Field | Type |
|---|---|
| stance rows (Stand, StandArmed, Crouch, Ladder, Seated) | 5 × GUID |
| per stance, in that order: `size` | `[u32; 3]` µm (record component order) |
| `heightCollider`, `groundContactEps` | `u32` µm each |
| `groundTraceSpreadSizes` | `[u32; 2]` µm |
| `capsuleAxis` | `[i32; 3]` ppm (pack basis) |
| `pivot`, `viewOffset` | `[i32; 3]` µm each (pack basis) |
| speed rows (Stand, Crouch): `walkSlow` … `default` | 2 × `[u32; 7]` µm/s |
| modifiers (standing, crouched): `strafe`, `strafeForward`, `backward`, `groundSlope` | 2 × `[u32; 4]` ppm |
| `inertia`, `inertiaAccel`, `airControl`, `airResistance` | `u32` ppm of 1/s each (the last two ppm) |
| `maxClimbAngle`, `minFallAngle`, `minSlideAngle` | `u32` µdeg each |
| `Mass` | `u32` g |
| `maxVelGround` | `u32` µm/s |
| `timeImpulseRecover` | `u32` µs |
| `jumpHeight` | `u32` µm |
| `useJump` | `bool` |
| default gait | `u8` (0–5) |

**`interior` (kind 8).**

| Field | Type |
|---|---|
| `owner` | `u8`: 1 vehicle, 2 environment |
| grid | option; inside: `gravity [i64; 3]` µm/s² (the extractor's type; admitted ≤ 2³⁰ per component), `inherit bool`, `extent u8` (0 whole frame, 1 box; environments only, vehicles 0), and for a box `min_um [i64; 3]`, `max_um [i64; 3]` µm — the extractor's bounds, unconverted (finding r10-5); `min_um ≤ max_um` per axis and both within the section's extent, else refused |
| apertures (a sequence of exactly the contact section's count) | per aperture: `role u8` (1 door, 2 gear, 3 other, §3.2), `open_ticks u32`, `close_ticks u32`, `open_play_ticks u32`, `close_play_ticks u32` (each at least its completion tick and at most 7,200, finding r35-a8, implementation note i8), `playable u8` (bit 0 open, bit 1 close; other bits zero), `initial_locked bool`, `origin [i32; 3]` mm (doors; zeros, and every other door field zero, otherwise; finding r34-k4, -k8, -k9) |
| lifts | per lift: entity id (string); `MaxSpeed u32` µm/s; `EasingDistance u32` µm; `OpenWaitTime`, `QueueWaitTime`, `IdlingPeriod` `u32` ticks; carriage objects (sequence of `u32`); carriage AABB at the rest stop, over both endpoints, `lo`, `hi` `[i32; 3]` mm; gates (sequence of `u32` apertures); stops (sequence: `position [i32; 3]` mm, landing doors as a sequence of `u32`); gateways (sequence: `aperture u32`, `arrived u8` — bit `n` set when `Arrived at n` closes it; round 34 drops the `legs` mask, finding r34-k3); `rest u32`; call sources (sequence, by entity id then interaction: entity id (string), interaction (string), `stop u32`, door verbs as a sequence of `aperture u32`, `verb u8` (1 open, 2 close, 3 toggle); at most 64 sources per lift and 8 verbs per source) |
| sensors | per sensor: `lo [i32; 3]` mm, `hi [i32; 3]` mm (the enclosing ship-frame AABB, `lo ≤ hi` per axis; finding r11-9), apertures (sequence of `u32`), `exit_delay u32` ticks |
| door links (finding r33-5) | per link, by ascending `source`, each source's links in §3.2's order (rig id, then data order): `source u32`, `on u8` (1 open, 2 close), `target u32`, `verb u8` (1 open, 2 close, 3 toggle); vehicles only (an environment's sequence is empty) |
| ladders | per ladder, in this order: entity id (string); transform `origin [i32; 3]` mm and `rotation [i32; 4]` (F4 row 8's quaternion at 2³⁰); `height u32` µm; `autoMountable bool`; per end (bottom, then top): `radiusWhenWalking`, `radiusWhenRunning`, `radiusOffset` `u32` µm, `approachAngle`, `facingAngle` `u32` µdeg (0 disables a test, as the runtime's ≤ 0; a negative record value is written as 0), `remountDelay u32` ticks; `playerHorizontalOffset`, `mountClimbDistanceFromBottom`, `stopClimbDistanceFromBottom`, `stopClimbDistanceFromTopBack`, `…Left`, `…Right` `u32` µm; the top exits `back`, `left`, `right` `bool` each; `movementSpeedUpwards`, `movementSpeedDownwards` `u32` ppm of rungs/s; `movementSprintUpSpeedScale`, `movementSprintDownSpeedScale` `u32` ppm; `movementAcceleration`, `movementInertiaDecayRate` `u32` ppm of rungs/s²; `userIgnoreStaticCollisions bool`; `animationTravelDistance u32` ppm of a rung; the climb loop's whole-length root rise `u32` µm; the nine clips (`mount_bottom`, `mount_top`, `dismount_bottom`, then `dismount_{back,left,right}_{left,right}` in that order), each `displacement [i32; 3]` µm, `rotation [i32; 4]`, `duration u32` ticks |
| seats | per `Seat` pose: `pose u32`; `enter_ticks`, `retract_ticks`, `select_ticks`, `deselect_ticks`, `deploy_ticks`, `exit_ticks` (`u32` each, each action on its own clock: body-timed 1 to 2¹⁶, rig-timed 0 to 7,200; finding r36-a5); exit end `position [i32; 3]` **µm** (the composed exit end, vehicle-local, unrounded: within the vehicle extent ±2¹⁸ mm it fits `i32` µm; finding r15-3) and `rotation [i32; 4]` |

The writer refuses a negative source value for any unsigned field (F8-1), except a ladder angle ≤ 0, which means
"disabled" and is written as 0.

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
   changes are read from the next tick, then the activation check (§4.5: walkers a newly in-force endpoint now
   penetrates are counted) and **the arrival check** (§4.5, finding r23-5: walkers a ship that joined their contact set
   in this stage 6 now penetrates are counted).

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
the latched `(frame, membership)` also equal the walker's. A latch's membership is never ahead of the walker's — at
`UC_WALK` execution it is the walker's own, and restore refuses a future one (§2.4, finding r10-6) — so a facing that
stopped applying never applies again. Without a live input the move is zero, no jump is taken and the stance stays.

- **Gaits** 0 WalkSlow, 1 WalkMid, 2 WalkFast, 3 RunSlow, 4 RunFast, 5 Sprint; default from the actor (`FastRun` = 4).
  A zero speed falls back to the nearest lower nonzero gait, else `defaultSpeed` (Declared).
- **Direction** `m = (f, r)` ppm, each in `[−10⁶, 10⁶]`; if `f² + r² > 10¹²`, `m ← ⌊m · 10⁶ ÷ ⌈√(f² + r²)⌉⌋` (F8-4),
  so `|m| ≤ 10⁶`.
- **Direction scale** (Declared selection of Sourced scales): `f > 0, r = 0`: 10⁶; `f > 0, r ≠ 0`:
  `strafeForwardSpeedScale`; `f = 0, r ≠ 0`: `strafeSpeedScale`; `f < 0`: `backwardSpeedScale`.
- **Facing vectors** `F = (cos ψ, sin ψ, 0)`, `R = (−sin ψ, cos ψ, 0)` in ppm (F8-3). In the pack basis +X is forward,
  +Y right: a positive yaw turns right.
- **Desired velocity** (frame axes, v-units) `v_des = ⌊s · c ÷ 10⁶⌋ · (f F + r R) ÷ 10¹²` per axis, truncated (F8-4),
  `s` the gait speed in v-units (≤ 6 · 10⁹) — **`s = 60 × speed`**, the actor's stored µm/s times 60, exact (a v-unit is
  1/60 µm/s: 7.2 m/s is 432,000,000; finding r29-k8: the conversion is a multiplication, so no rounding is involved;
  review r29's `round_half_away(speed ÷ 60)` would divide by 3,600), `c ≤ 10⁶`. The rounded facing vectors are not exactly unit (at 45° both
  components of `F` are 707,107 ppm), so the bound is registered as it is (finding r6-14): each entry of `[F R]` is
  within 0.5 ppm of the exact rotation, so `|v_des| ≤ s · (1 + 10⁻⁶) ≤ 6,000,006,000 < 2³³` (full forward input at
  45° and 6 · 10⁹ gives about 6,000,001,857). No later bound uses `s` itself. `groundSlopeSpeedScale` is 0 in
  the data and is applied as "no slope scaling" (a nonzero value is refused at admission until a later package reads
  it).

### 4.3 One Walking tick, in order (finding r5-7)

Let `g` be the walker's gravity (µm/s², frame axes, §5.1), `g₀` the grounded flag at the tick's start, `v_old` the
stored `support_vel` (the support's point velocity at the tick it was recorded). All velocities saturate at ±100 m/s
(6 · 10⁹ v-units) per axis (§3.4, §9.2).

0. **Choose the law: support revalidation.** The **grounded law** runs when `g₀ = 1`, `g_z < 0` and the stored support
   is **valid** at tick `k`: its owner is live with the stored generation and is a member of the walker's contact set
   at `k` (§4.4); its triangle is still eligible — for an aperture-bound object with open triangles, **the stored
   endpoint is the one the aperture's collision selects at `k`** (an endpoint change invalidates the support, so a
   walker on a horizontal ramp that opens into a vertical endpoint cannot jump from it; finding r6-2); an object without
   open triangles keeps its rest triangles in both states, so its support survives the aperture's change; a carriage
   triangle's lift exists; **and the triangle is still a support by the same tests that recorded it** (round 12's sweep):
   walkable for the actor against the walker frame's +Z carried to the support's end pose — §4.6's full-precision
   `ẑ_m` and its one comparison, as at selection (finding r33-2) — (a deck that has rolled past `maxClimbAngle` is no
   longer one), its transport within `V_sup`. Then `v_sup` is the support's **transport of the feet** this tick (§4.6, finding r7-10):
   the support-local point `s = f₀` carried into the member's frame once with the **start** pose's inverse (finding r18-7), then `s` carried out with the
   end pose **minus `s` carried out with the start pose** — a displacement in s-units, which is a velocity in v-units
   over one tick, **exactly zero when the two poses are equal** (finding r17-7: F4's quantised rotation and its
   transpose are not exact inverses, so a round trip `f₀ → s → f₀` is not). The **transported
   starting feet** are `f₀'`, **the feet the transport actually reached** (findings r7-5, r27-4): `f₀ + v_sup` when the
   transport is clear, the feet where it stopped at the skin otherwise (§4.5) — never the full requested transport of a
   blocked carry — and the probe's **reference height** is
   **`ref = min(f₀'_z, z_s)`**, `z_s` the support triangle's plane height at `f₀'`'s horizontal position (its end pose):
   feet held above their support (§4.6 step 4) never raise it (finding r12-1). The step limit itself is measured from
   the support's surface under each contact, `z_S(c)` (the grounded tick, below; finding r13-3). Otherwise the **airborne law** runs, and the support is cleared,
   `grounded ← 0`: the walker was airborne, its support is gone (a door opened under it, its ship was destroyed or
   re-created, its member left the contact set), or gravity no longer pulls toward −Z.
1. **Grounded law.** `u = vel − v_old` (the velocity relative to the support it was stored against).
   - Horizontal: `u_xy ← u_xy + round((v_des − u_xy) · k_i ÷ (6 · 10⁷))` per axis, **rounded to the nearest integer,
     half away from zero** (F8-5; finding r29-k4: the bracket `⌊…⌉` meant that rounding, never a floor, which would
     differ for negative fractional gaps, in braking and reversals), `k_i = inertiaAccel` when
     `|v_des|² ≥ |u_xy|²` (squares in `i128`), else `inertia`. At 50/s a tick closes 5/6 of the gap; a gap of one
     v-unit rounds to one for any `k_i ≥ 30/s`, so the target is reached exactly; an admitted rate `25/s ≤ k_i < 30/s` stops where
     the step rounds to zero, short by less than `3 · 10⁷ ÷ k_i` v-units (at most 1.2 v-units: below 0.02 µm/s). Zero inertia is not admitted (§3.4, round 8), so the special
     case of round 6 is gone. **The law is
     Declared** (CryEngine's reading of the two fields); the rates are Sourced.
   - **Along the support** (findings r12-4, r13-2, r13-3): `u_z ← ρ`, the support plane's rise along the walker's own
     horizontal motion, `ρ = −(n̂_x u_x + n̂_y u_y) ÷ n̂_z` (F8-20), `n̂` the support triangle's unit normal in the
     walker frame at the tick's end pose (`n̂_z ≥ cos 70°`, walkable). `u` is then the walker's **tangent velocity**
     relative to its support: zero vertical on a level floor, as before.
   - **Jump.** If the input is live and its jump sequence differs from `jump_seq`, the sequence is **consumed**
     (`jump_seq` ← it) in every case; the jump happens when also `useJump` is set, the stance is Stand or Crouch and the impulse is positive (finding r9-11: with `jumpHeight = 0`, or a gravity too weak for one v-unit, `v_j = 0`, the sequence is consumed and nothing else changes —
     the walker stays grounded with its support): `u_z ← ρ + v_j`, `v_j = 60 · ⌊√(2 · |g_z| · jumpHeight)⌋` (F8-6), `v_j > 0`, and `jumped ← 1`.
   - `vel ← u + v_sup` (always), **fitted to the limits along the slope** (below; finding r24-4) — on a jump's takeoff
     the tangent part `(u_x, u_y, ρ) + v_sup` is fitted first, then `v_j` added and the result saturated per axis at
     ±6 · 10⁹ v-units (the walker leaves its support, so no tangent is owed): a rider moves with **this tick's** support transport, so a rider of an accelerating
     carriage stays on it, a stationary rider on a rotating deck stays at its deck point (the transport follows the
     arc, where the instantaneous `Ω × r` would drift it outward, about 1.47 m a minute at 10 m and 30°/s), and a jump
     takes off with the carriage's takeoff-tick displacement. Gravity does not act this tick. **On release** (the next
     tick's airborne law, or a relocation, which carries `vel`) the walker inherits this `vel`, the tick's actual
     displacement **along its slope**.
   - **Fitting a tangent velocity to the limits** (finding r24-4, Declared). Per-axis saturation of a tangent
     velocity can turn it into the support: a Player landing uphill on `z = 1.1 x` (47.73°, walkable) at 100 m/s
     horizontally needs 110 m/s vertically, and saturating that axis alone stores `(100, 0, 100)` m/s, 6.73 m/s into
     the plane along its normal, which the publication and a relocation would carry. So wherever a grounded tangent
     velocity `t = (u_x, u_y, ρ(u)) + v_sup` is formed — here, and when the ground step records a landing's (step 4) —
     and some axis exceeds ±6 · 10⁹ v-units, the **support-relative horizontal velocity** `u_xy` is reduced instead:
     the exact scaled point `a = φ · u_xy`, `φ = min_k (6 · 10⁹ − sgn(c_k) · v_sup,k) ÷ |c_k|` over the exceeding axes,
     `c = (u_x, u_y, ρ(u))` (each component of `c` is linear in `u_xy`, `ρ` included; `|v_sup,k| ≤ 6 · 10⁸`, so `φ > 0`),
     an exact rational in `i128`, then **a neighbouring horizontal lattice point** (finding r25-6): the four per-axis
     floor/ceiling roundings of `a`, ranked by distance to `a` (ties x before y, floor before ceiling), each with its
     `ρ` recomputed (F8-20) and `t` re-formed, and the first whose `t` fits all three limits is taken. Independent
     truncations toward zero can raise the rise past the limit — on the admitted 68.2° plane `z = 2x + 1.5y`, a landing
     with `u_xy = (−60,000, 5,700,000,000)` v-units (`ρ = 8,549,880,000`) truncates to `(−42,105, 4,000,056,141)`, whose
     exact rise 6,000,000,001.5 rounds to 6,000,000,002, two over (round 24 claimed one); the ranked search takes
     `(−42,106, 4,000,056,141)`, rise 5,999,999,999.5 → 6,000,000,000. **When none of the four fits** (only when two
     axes bind together), `φ` is recomputed with a 5 v-unit margin on every axis and `a` truncated toward zero: a
     horizontal rounding moves the rise by less than `(|n̂_x| + |n̂_y|) ÷ n̂_z ≤ √2 tan 70° < 3.9` v-units and F8-20 adds
     less than one, so that point always fits. The stored velocity is the plane's tangent within F8-20's rounding, with
     no per-axis saturation. The Player's landing stores about `(90.91, 0, 100)` m/s, along
     the plane, and releases along it.
2. **Airborne law.** `vel ← vel + g` (exact: µm/s² are v-units per tick). A jump sequence that differs is consumed and
   ignored. No input acts (`airControl` 0), no drag (`airResistance` 0). A grounded walker whose gravity stops pulling
   toward −Z (`g_z ≥ 0`) keeps the velocity it had, its support's included, plus `g`, and its live input stops acting.
3. **Move** (§4.5): under the grounded law the support's transport `v_sup` is swept first (it stops at the skin on
   newly met geometry), then Phase A moves the feet by the slope-following support-relative part `vel − v_sup`; under
   the airborne law Phase A moves them by `vel`. No member pushes the walker (round 26). Every sweep of the tick — the
   transport, Phase A, a step-up's legs, the ground step's adjustment — meets the position bound's faces like any wall
   (§4.4 item 4, §9.2; note i37): a transport stopped there achieves only what it moved (`v_T`), a slide follows the face,
   and a step-up whose leg the bound stops is an obstructed step (it resumes the ordinary slide from the backed-off hit
   pose); nothing is cut or clamped after the motor.
4. **Ground** (§4.6), when `g_z < 0` and either the grounded law ran and `jumped = 0`, or the airborne law ran
   (whatever the sign of `vel_z`: a walker rising in its frame can be descending relative to a rising support, finding
   r6-4; §4.6's crossing test decides). Otherwise `grounded ← 0`, support cleared. A recorded support stores
   `support_vel` = its transport this tick of the committed feet — taken into the support with the **end** pose's inverse,
   then the end-pose carry minus the start-pose carry of that one point (§4.6; finding r18-7), so next tick's `u = vel − v_old` is the walker's own relative velocity; and the
   stored `vel` is the walker's tangent velocity **on the support just recorded** — its horizontal relative velocity
   with that support's `ρ`, plus `support_vel`, fitted to the limits along the slope (step 1; finding r24-4) — so a walker that moves from one plane to another releases with the
   slope it stands on.

**The grounded tick, as one law** (round 13: findings r12-4, r13-1, r13-2 and r13-3 restated together; Declared).
Under the grounded law a walker's height changes in exactly two ways: **along its support** (the support's own
transport and the slope it walks on, `ρ`) and **by the ground step** (a step up or down, which only the step test
admits). So:
- **The move follows the support plane.** `vel` carries `ρ` (above) and `d₀ = vel`, so the body moves parallel to its
  support and keeps the stance clearance rule's two skins (§3.4): round 11's 800 mm actor walking uphill on the 4:3
  plane at 93 mm a tick covers 93 mm horizontally every tick, where a horizontal sweep would hit the plane after about
  2.5 mm and keep only 34.28 mm (review r12). Horizontal gait speed holds on slopes, uphill and down (the data's
  `groundSlopeSpeedScale` is 0: no slope scaling).
- **The slide never lifts the walker off its plane** (riser blocking, finding r13-1; restated in round 26: **riders are
  transported, moving members are obstacles**, §4.5). (On the takeoff tick of a jump the move is airborne and gets the
  full three-dimensional response, §4.5, finding r15-8.) Under the grounded law the walker's motion in a tick is, in
  order (round 26, the coordinator's decision: no member pushes a walker in Phase 1):
  - **The transport.** The support carries the feet by its transport `v_sup` (step 0), and **that transport is itself
    swept** (finding r26-1) against everything outside **the support's rigid part** (finding r28-3: for a carriage support that
    carriage, for any other support its member's non-carriage geometry) — static geometry, quasi-static ships other
    than the support's, and every carriage but the support's own, a carriage of the supporting ship included, each as §4.5's Phase A geometry (a moving
    carriage as its whole swept volume for the tick). Newly met geometry **stops the transport at the skin**: the
    rider keeps the rest of its support's motion as a **declared lag** — its feet no longer at the support point — and
    the ground step decides the rest (§4.6: the probe finds the support above or below the feet; an adjustment
    obstructed going up leaves the walker blocked at `f₁`, grounded on its support, counted in `walk_blocked`). So a
    rider lifted into a fixed ceiling stops at the ceiling's skin and the deck rises past its feet (round 23's release
    is this lag), and review r26's walker on a ship's ramp outside the ship's grid, carried 100 mm toward a hangar wall
    40 mm away, stops a skin short of the wall instead of starting the next sweep 60 mm inside it.
  - **Phase A, the walker's own move** (its support-relative tangent move `vel − v_sup`), collides and slides from the
    transported feet against **every member as an obstacle** — static geometry and quasi-static ships at their end
    poses, the support's own carriage at its end offset, and every other carriage as **its whole swept volume for the
    tick** (§4.5: the walker can never move into space a carriage occupies at any time in the tick) — with **the
    support-plane equality**: with `h(y) = y · n̂_S` the height change across the support plane, every response keeps
    `h(y) = h(y_d)`, `y_d` the remainder before it — an **equality face** of §4.5's bounded problem, with no lift from
    anything. Every contact keeps its **full** normal, so in the plane a contact limits exactly the in-plane motion
    that approaches it (`n_t · y ≥ −a`, `n_t = n̂ − (n̂ · n̂_S) n̂_S`), with no threshold and no normalisation: an obstacle
    stops the walker's motion into it and the walker slides along it, never up it, and a surface nearly parallel to
    the support cannot push the feet through it (review r22's Player under a static ceiling descending 1 mm per
    2,000 mm of forward travel, `|n_t| = 5 · 10⁻⁴`, which round 13's projected normal answered with 0.050 mm **down** a
    tick, now stops with its feet on the floor and its sideways travel kept). Risers block exactly as on a parked
    floor, and **the step-up is the only way up**: rounds 13 and 17's law, with every obstacle stationary.
  **No member pushes a walker** (Declared, Phase 1; pushes are §18's Phase 2 follow-up). Riders are transported by their
  support; a lift's departure check keeps walkers out of its swept path and a closing door waits for its doorway
  (§6.2–6.3); ships are parked or walked in their own frame; supports faster than 10 m/s carry no walker. A moving
  member that reaches a walker anyway — after a restore, a `Place`, or one that walks into the path after the
  carriage departed — is **not resolved by pushing**: the walker is not displaced, the overlap is counted in
  `walk_overlaps` at Phase A's start classification, and the walker leaves by the start-penetration rule (§4.5, §12).
  Rounds 22–25 let moving members push the walker and each structure for pushes produced new ways through a refused
  riser or into static geometry; with no pushes, nothing but the walker's own move and its support's transport moves
  it, and neither can climb. The in-plane normal `n_t` remains the step-up's
  trigger (`|n_t| ≥ 10⁻³`, below). A riser taller than the leg gap is exactly one the body meets (its lowest sphere is centred `g + r` above the
  feet with radius `r`, so an edge at `g + 1 mm` touches it and one at `g − 1 mm` does not), so **a refused tread
  blocks the forward motion that would cross its riser**: review r13's Player 50 mm short of the 591 mm tread no longer
  rides up the edge on its rounded body to end 42.54 mm over it; it stops with the body touching the edge, its feet
  about 27 mm short of the riser, and stays there under continued input. A tread at or below `g` passes under the body
  and the probe steps onto it. **One height tolerance for stepping and blocking** (finding r15-2): the touching rule
  lets the body come to `r − 0.25 mm` of an edge without being blocked (§4.5), so a riser up to `g + 0.25 mm` can pass
  under it; **the step limit is therefore `g_s = g + 0.25 mm`**, and the two agree exactly: over a box of height `h`
  the body's distance to its top face is `r − (h − g)`, which the touching rule never lets fall below `r − 0.25 mm`, so
  the feet can never be over a riser the probe refuses (`h > g_s`), and every riser the body lets pass is one the probe
  may step onto — **when an endpoint probe selects it** (findings r21-7, r22-4, Declared). The ground probe runs once
  a tick, at the committed feet (§4.6), and the walker stands on the support that probe **selects**: the first
  candidate group in time, so a tread competes with the floor only where the descending sphere meets the tread before
  the floor — within `√(r_g² − (r_g − h)²)` of its edge for a tread `h < r_g` above the floor (a 1 mm lip within
  √(125² − 124²) ≈ 15.78 mm for the Player's 125 mm probe), within `r_g` for a taller one. A tread the body passes
  over (riser at most `g`) that **neither the previous tick's probe nor this tick's selects** is crossed at the
  support's height and never stepped onto (the leg gap is not collision geometry; nothing penetrates, the body clears
  the tread). Whether that happens depends on **the tick's actual horizontal travel**, not on a gait speed: the
  Player's own data produces it — a legal landing that keeps 100 m/s horizontally leaves, after the first grounded
  tick's 50/s inertia step toward the 7.2 m/s sprint, 22.67 m/s, **377.78 mm of grounded travel** in that tick, so
  from 180 mm short of a 2 mm, 589 mm rail both endpoint probes miss it and the body clears it — and at steady gait a
  low tread can be passed outside its narrow selection region (the 1 mm lip, entered and left within one 93 mm tick
  without either probe within 15.78 mm of its edge). At admitted extremes the same: a 62.5 mm probe at 12 m/s (200 mm
  a tick) from 100 mm short of the 2 mm, 589 mm rail ends 98 mm beyond it and stays on the floor, while the 590 mm
  rail, which the body meets, is stepped onto by the step-up's second settle and the 591 mm one blocks; at 120 mm a
  tick the 589 mm rail is selected by the end probe and stepped onto. (Round 21 stated the condition as
  `w < |Δf_xy| − 2 r_g` and "never for the Player", from a 120 mm-a-tick maximum that a landing exceeds, and from the
  probe's nominal radius, which overstates a low tread's selection region.) Detecting treads along the whole grounded
  path was weighed and not adopted: it would add a horizontal probe sweep to every grounded tick, and what it would
  change is a tread at most a leg gap high that the body passes over. Review r15's actor (360 mm radius, 589.889 mm leg gap) approaching a 590 mm box at 1 mm a tick from a
  clear pose — round 14 let it creep through the touching band and cross the box at floor height, the probe refusing
  the 0.111 mm excess — now steps onto it; a riser 0.26 mm above its leg gap stops it at the band. On a slope the body rides lower over the surface (`(g + r) cos θ − r` along its normal),
  so it meets, and blocks at, some risers lower than `g`: there the climbable step is what the body clears (Declared; the
  step test still bounds it by `g`). A **moving carriage** other than the support's is an obstacle over its
  whole swept volume and never moves the walker (round 26). So review r14's 591 mm box on
  the rider's own rising carriage blocks exactly as on a floor at rest — round 13 exempted every moving carriage, gave
  the box's edge its full normal, and carried the feet 42.54 mm past the riser and 6.19 mm up.
- **The step-up: one rule** (findings r16-1, r17-2, r17-3, r17-4; restated in round 17 as the conventional step-up).
  Riser blocking alone can stop a walker for good at a tread it may climb: review r16's walker (the Player's 360 mm
  radius and 590 mm leg gap, a 62.5 mm probe) 100 mm short of a 590 mm box, moving 120 mm, meets the box's top edge
  with its body about 0.849 mm before the face, the 1 mm backoff leaves the feet at the start, and from there the probe
  cannot reach the tread. So:
  - **When.** Under the grounded law (not on a takeoff tick), at the first hit in a tick on a member at rest relative to
    the support whose in-plane normal is defined (`|n_t| ≥ 10⁻³`: something walked into), **and whose contact point
    `c_h` is a possible step** — `c_h_z − z_S(c_h) ≤ g_s` above the support's surface under it. **`c_h` is the query's
    contact point in the hit member's local coordinates, carried to that member's end pose** (finding r19-4), the pose
    at which `z_S` and the step-up's geometry are taken: on a carriage descending 60 mm while the walker approaches a
    590 mm box standing on it, the edge met at `t ≈ 0.826` compared at that time with the floor at the tick's end would
    read 600.4 mm and refuse a legal step; carried with its carriage it reads 590 mm, as on a parked one. A hit higher on the body
    (a wall, a table edge above the leg gap) is never a step and goes straight to the slide.
  - **Which geometry each leg tests** (findings r17-4, r26-9). The step-up is part of Phase A, after the transport:
    **every leg — the rise, the advance, each settle's vertical adjustment — sweeps against Phase A's geometry**: static
    geometry and quasi-static ships at their end poses, the support's own carriage at its end offset, and every other
    carriage as its **whole swept volume for the tick**. The **final check** is the commit check of the settled pose
    (§4.5), against geometry fixed at the tick's end, which Phase A's geometry contains. There is no separate end check:
    round 25's two contracts — legs against frozen start poses, the settled capsule against end poses, while the
    fixture asked for any carriage ending on the raised path — differed for a narrow carriage ending across the middle
    of the advance and clear of the settled capsule; now the advance meets that carriage's swept volume, wherever on
    the path it lies during the tick, and stops there (Declared: a step-up never passes through space a carriage
    occupies at any time in the tick).
    **Each leg is an ordinary sweep with §4.5's start classes** (finding r18-4): a triangle it starts touching takes the
    touching rule — a tangent or outward leg proceeds, an inward one beyond its allowance ends the leg there — so a side
    wall tangent to the walker (which the ordinary slide admits) never cancels a stair beside it; a leg that starts
    **penetrating** a triangle not already in the walker's overlap set rejects the step-up (a carriage's swept volume
    lying on the raised path).
  - **With the support, once** (findings r20-2, r26-1). The transport has already carried the feet with the support,
    and the support's own carriage is at its end offset, so the walker and its own stair are always compared at the same
    carriage pose — no separate carry; static geometry over the raised path of a rising lift is met by the transport or
    by a leg, never penetrated. So on a carriage **rising** 60 mm during review r19's 120 mm approach from 100 mm
    short, the walker and the box are compared on the carriage, where round 19 had left the walker at the old `f_b`
    while the box stood 60 mm higher, its edge 316.23 mm from the 360 mm lower sphere — a new penetration that rejected a
    legal step.
  - **Rise.** From the backed-off pose (the end of a clear sweep) the capsule sweeps straight up **as far as is
    clear, up to `g_s`** (a hit stops it, backed off by the skin): a slab overhead lowers the rise instead of cancelling
    the step (finding r17-3).
  - **Advance.** At the risen height, the capsule sweeps the rest of the move's **support-relative** horizontal
    displacement, one straight sweep; a hit ends the advance
    there, backed off. A parked, a rising and a descending carriage therefore end the step-up at the same
    carriage-local pose.
  - **Settle**, at most twice. The ground probe under the grounded law (the support's step test, `c_z − z_S(c) ≤ g_s`
    or coplanar), then the vertical adjustment **up or down** to its `z*` (the rise may have stopped below the tread,
    finding r18-3): first at the advance's end; **and if that settles onto anything but the blocking edge's tread, again
    where the advance first enters that tread** (findings r18-5, r19-3): the **blocking tread** `T_b` is **the connected
    walkable tread at the blocking edge** (finding r20-4), not one triangle: the walkable triangles of the hit member
    whose surface lies within 1 mm of `c_h` (end pose), and every walkable triangle of that member joined to them
    through shared edges and coplanar with them (unit normals within 10⁻⁶, offsets within 1 µm), gathered within **the
    tread box** — so the outcome does not depend on how a level top was triangulated. **The tread box is its own query**
    (finding r21-6), not the advance's: after a full rise the advancing capsule's lowest point is `g + g_s` above the
    old floor (1,180.25 mm for the Player), so the advance's swept box, enlarged by 1 mm, does not reach a 590 mm rail's
    top. The tread box is the AABB of `c_h` enlarged by 1 mm and of the second settle's probe over the advance's
    horizontal path: horizontally the feet's path from the advance's start to its end, vertically from the risen feet's
    height less `g + 1 mm` to `max(f_s_z, risen) + g + 2 r_g + 2 mm`; it is a walker-shaped box within §4.4's bound of
    10.1 m on every axis (horizontally the advance, below 3.18 m, plus `r`; vertically `2g + 2 r_g + g_s` plus the
    move's own rise along its support, below 7.5 m). `T_b` is the connected set **within
    the box**: seeds and joined triangles are those of the hit member whose AABB meets it, the connection through shared
    edges (exact integer vertex pairs) among those triangles; a tread that leaves the box and re-enters it is counted
    only in its part joined to the seeds inside the box (Declared). The second settle puts the
    feet at the **first parameter of the advance's horizontal path inside the union of `T_b`'s finite footprints** (no
    second settle if the path never enters it); triangle keys only break ties among triangles entered at that same
    parameter. **The entry on the lattice** (F8-21): each footprint's vertices are carried into the walker frame at the
    member's end pose by F4's integer carry (F8-7), so footprints and path are integer s-units; each crossing's
    parameter `num ÷ den` is exact in `i128` (0 when the path starts inside a footprint); **the least is chosen by an
    overflow-free rational comparison** (finding r22-2): never by cross-multiplication, whose products reach 170 bits
    (review r22 found 139 bits after reduction, with a member at 60°, edge endpoints within 201 m per axis and a 223 mm
    advance), but by **quotient and remainder** — compare `⌊n₁ ÷ d₁⌋` with `⌊n₂ ÷ d₂⌋`; if equal, compare the
    remainders' fractions `r₁ ÷ d₁` and `r₂ ÷ d₂` by comparing their reciprocals `d₂ ÷ r₂` with `d₁ ÷ r₁` in the same
    way, the order reversed (a zero remainder is the least); every operand is at most an original numerator or
    denominator, the steps are Euclid's (at most about 2 log_φ 2⁸⁵ ≈ 245), and exact ties are detected exactly, then
    broken by triangle keys; and the entry feet are the path's start plus `t_e` times the advance's horizontal displacement, **rounded per
    axis to the nearest s-unit, half away from zero**, at the risen height. The rounded point lies within one s-unit
    per axis of the swept path, far inside the probe's 62.5 mm reach and the commit check's margins, and the second
    settle's vertical adjustment starts there. Review r21's approach: from `(−100, 0)` mm moving `(201, 96)` mm toward
    the 2 mm, 590 mm rail at `x = 0…2`, the path enters at `x = 0`, `y = 3,200 ÷ 67` mm = 171,940,298.507… s-units,
    so the entry feet are `(0, 171,940,299)` s-units and the walker commits there on the rail's top, `z` = 590 mm
    (2,124,000,000 s-units). Round 19 chose one triangle first: review r20's rail top split at `y = 75` mm, approached from `(−75, 1)`
    by `(150, 149)` mm, meets the edge at `y ≈ 74.657` and first enters the rail at `y = 75.5`, beyond the seam, so with
    the lower triangle holding the least key the second settle never ran. An oblique approach is covered: from `(−75, 0)` by
    `(150, 150)` mm toward a 2 mm rail at `x = 0…2`, the body meets the rail's edge near `(0, 74.15)`, no point of the
    advance lies over that contact, the path enters the rail's top at `(0, 75)`, and the walker settles there. So a
    narrow tread is not overshot: at an admitted 12 m/s (200 mm a tick) from 100 mm short of a 2 mm rail 590 mm high,
    the advance ends 98 mm beyond the rail, outside the 62.5 mm probe's reach, and its landing is not the rail's tread;
    the second settle, over the rail's edge, finds the rail's top and the walker stands on it that tick (and steps down
    beyond it on a later one).
  - **Accept only onto the blocking obstacle's own tread** (finding r17-2). The step-up commits only if the rise was at
    least the height the edge needed (the advance passed `c_h` without a hit there), the settle found a candidate, the
    adjustment reached `z*` unobstructed, the commit check passes at the end pose, **and the settled support belongs to
    the blocking tread `T_b`** (the connected walkable tread at the edge, defined under Settle; its surface within 1 mm
    of `c_h`): the walker stands on the top of the edge it hit, and that top passed the step test. Review r17's 591 mm rail 2 mm
    thick, with a landing 1 mm above the floor just beyond it, is not crossed — the settled support (the landing) lies
    590 mm below the rail's hit edge, and the rail's own top is refused — while an otherwise identical 590 mm rail is
    stepped onto.
  - **Then.** On success the step-up's end pose is Phase A's end (its slide stops there), and the settled candidate is
    the support. On rejection nothing of it remains: the walker is at the backed-off pose `f_b` as it was at the hit,
    and Phase A's ordinary in-plane slide runs from `f_b`.
  So review r16's walker steps onto the 590 mm box, a 591 mm box beside it keeps blocking, review r17's slab at 1,800 mm
  **ending at `x = −345` mm** (the box face at `x = 0`) no longer strands it — the rise stops at the slab, the advance
  passes the edge, and the settle rises onto the tread, where the standing capsule clears the slab by 365 mm (finding
  r18-3; round 17 wrote −245 mm, which leaves 265 mm and puts the slab 95 mm into the capsule on the tread) — while with the
  slab ending at `x = −245` mm **the settle's upward sweep is obstructed by the slab's edge** before the feet reach the
  tread (the axis ends 265 mm from it), so the adjustment is not unobstructed and the step-up is rolled back (finding
  r19-6); the commit check's own refusal is exercised by a forged end pose (§10). The step-up's
  sweeps lie within §9.2's adjustment and walker-box bounds (a rise of at most `g_s` ≤ 1.2 m; the advance at most the
  move).
- **The step test measures only height beyond the walker's slope** (finding r13-3). The step limit applies to a contact
  `c` on a triangle `T` as the climb above **the support's own surface under it**, `c_z − z_S(c) ≤ g_s` (`g_s = g + 0.25 mm`, the
  riser bullet above; finding r15-2), with `z_S(c)`
  the height of the support triangle `S` (end pose) at the point of its horizontal footprint nearest `c_xy`; and **a
  contact on a triangle coplanar with `S`** (unit normals within 10⁻⁶, plane offsets within 1 µm, end pose) **is the
  walker's own slope and passes** without it. So review r13's actor (150 mm radius, 350 mm leg gap, 62.5 mm probe,
  60°, 15 m/s) climbing `z = 1.5 x` — 250 mm forward and 375 mm up in a tick, its probe meeting the plane about
  453 mm above the start — keeps its support, on one large triangle and across a coplanar seam; a distinct 591 mm tread
  on a level floor is measured from the floor (`z_S` is the floor's height, whatever the feet's), so held or raised
  feet never raise the base (finding r12-1's ratchet stays closed); and at the top of a ramp the clamp to `S`'s
  footprint measures a tread on the landing from the ramp's top edge, not from the ramp's plane extended past it.
- **Release keeps the slope's velocity** (finding r13-2). The stored `vel` is the tangent velocity, so leaving the
  support — a relocation (which carries `vel`), a ledge, a lost support — keeps the descent or climb it had: review
  r13's Player at RunFast down a continuous 45° ramp through a level ship's grid boundary relocates with
  `vel_z = −93` mm a tick, falls 95.7 mm the next tick while the ramp drops 93 mm, crosses it (`h₁ ≈ −2.7` mm) and is
  grounded again on that tick (round 12 stored `vel_z = 0`, refused the ramp at `h₁ = +90.3` mm and floated for metres
  with steering disabled). Uphill the same holds with the signs reversed.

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
   query's own axis is inside that ship's grid (below; never the ship-upright membership axis, finding r33-3); through
   the links.
4. **The position bound's six faces** (§9.2, note i37): the closed box `±2²²` mm about `W`'s origin, fixed in `W`,
   bounding the **feet** (not the capsule). A face is met where the feet's sweep leaves the box, at `t = s ÷ o` (`s` the
   feet's exact distance inside the face, `o` their outward displacement, `o > s`), its normal inward, its contact the
   feet at `t`; within `2 δ_h` it is a touching contact of allowance `s` (never beyond the bound). Every sweep meets it —
   the support's transport, Phase A, the step-up's legs, the ground step's vertical adjustment — and responds as at any
   wall (F8-9's backoff, the slide along it), so the feet never leave the box. A bound face is no triangle: never a
   support, a step or an exit's obstruction (§8 bounds the exit's final feet itself), never penetrated, the farther of
   no opposing pair (its `δ` is 0). Ties sort it after every member's face.

**The `Hull` layer: by the capsule's reach** (findings r29-1, r30-1, r30-2, r31-1, r31-2; one geometric rule). The
tick-start rule above decides only the start. **A ship's `Hull` is an obstacle for a query of the walker's capsule — a sweep, a zero-length cast, the commit
check — whenever the swept capsule
may reach outside the union of that ship's `Grid` objects** — that is, whenever (a) **the query's own axis** is not inside
the union at the sweep's start (§5.2's exact axis containment, applied to that segment), or (b) **a cast of the capsule inflated to
`r + 2δ_h`**, along the sweep's own displacement against **every** `Grid` triangle of that ship — each object's, **a face buried
inside another object included** (Declared, finding r32-4: the cast does not filter faces by the union, so the `Hull`
also activates near a buried face, metres from the union's boundary; cheaper than filtering, and conservative), after locality, under §4.5's narrow
phase and contract, start contacts included, reports any contact — the swept axis comes within `r + 2δ_h` of a grid
face somewhere on the path. When it is, the `Hull` is part of the sweep over its whole path, with the ordinary
start classes at its start pose; otherwise it is not. This is §5.2's own machinery — exact axis containment, and
axis-to-grid distance under the same contract — so §4.4 and §5.2 cannot disagree, and round 30's centre-path test, its
rational crossing points and their comparisons are gone (finding r31-3's 133-bit comparison no longer arises).

**Which axis** (finding r33-3). §5.2's predicates take their segment as an argument. **Both parts of this test pass
the query's own axis**: the segment `c ± û h` of §4.5, the walker frame's +Z carried into the ship as the query
carries it, at the query's start for (a) and swept along its displacement for (b). **Membership alone** passes the
ship's upright capsule built on the carried feet (§5.2). In the walker's own ship the two are the same segment. In a
ship of member 2 or 3 that is rolled relative to the walker's frame they differ, and neither result ever stands in
for the other. Review r33's case: a ship rolled 90°, the walker's feet at ship-local `z = 0` and a grid box between
`z = 800` and `1,400` mm. The ship-upright membership axis meets the box. The walker's own axis lies horizontally at
`z = 0`, 800 mm below the box and beyond its 360 mm radius, so (a) finds it outside the union and the `Hull` is an
obstacle: an exterior hull wall in the walker's path stops it. Reusing the membership result for (a) would have omitted that
wall. For (a)'s parity ray (§5.2) on the query's own segment, whose centre is in general not a lattice point, the ray
starts at that centre rounded to the nearest s-unit, half away from zero per axis. That point can differ from the
segment's own parity only within one s-unit of a grid face, where (b) already makes the `Hull` an obstacle.

**Why no hull wall is first met already penetrated.** By §4.5's contract a cast with radius `ρ` reports a contact
whenever the exact minimum distance is at most `ρ`; so a sweep without the `Hull` kept its axis **more than `r + 2δ_h`
from the grid boundary** throughout, and its end — the next sweep's start — is farther than `r + 2δ_h` from every point
outside the union. An exterior hull triangle (outside the union) is therefore beyond the touching band at the start of
the first sweep that includes it, and that sweep meets it as an ordinary hit. So the walking approach split across
ticks is safe: review r31's standing walker at 93 mm a tick from `x = −400` mm toward a grid face at `x = 0` and a
closed wall at `x = 100` mm keeps the `Hull` from the tick whose inflated sweep reaches the face (its axis then still
more than 461 mm from the wall) and stops on the wall's near side, where round 30 omitted the `Hull` for every move
inside the grid, met the wall first at 128 mm, "penetrated", and walked through it; the 100 m/s approach and the 500 mm
wall stop likewise, and through an open aperture the walker leaves the grid and relocates.

**Declared trade-off.** A walker inside the grid within `r + 2δ_h` of a grid face has the `Hull` active and can be
blocked by hull triangles that lie inside the union there — a doorway's frame, a hull plate the grid encloses, also near a buried face of an inner
grid object — and a hull triangle inside the union can be met already touching or penetrated at the start of the first sweep that includes
it (start classes as usual). An open exit is an **aperture**, whose open endpoint removes its own triangles, so the
rule should never close one; PR 2's real-pack tests (§10, "Real packs") assert it: for **the C2's rear ramp and side
door, the Golem's entry door** and every aperture the automation walks through, with the aperture open, a capsule swept
from inside the grid out through the opening with the `Hull` active meets no `Hull` triangle; a real opening that fails
is reported, with the triangles named, before PR 2 merges. Inside the grid more than `r + 2δ_h` from every face the
`Hull` is inactive, as `contact::walk` has it.

Members are ordered 1, 2, then ships by persistent id. Another frame's geometry is queried in its own coordinates: the
query's start and displacement are carried down or up the links (F8-7), the capsule axis carried as a direction, the
hit normal rotated back. **A carry a link refuses refuses the walker's whole move for the tick** (position and velocity
unchanged, counted in `UcStatus`; Declared): the walker never moves through geometry it could not test.

**Locality rejection** (findings r3-5, r4-7, r5-9). **Every query of every shape** — the sweeps and zero-length casts of
§4.5, the ground probe and its vertical adjustment (§4.6), the stance clearance casts (§4.7), the grid tests (§5.2: the local boundary query and the parity ray, each with its own box, finding r16-4),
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
- **a carriage**: its AABB at the tick's offset — or, as an obstacle to a walker that does not ride it, swept over the
  tick's offsets (§4.5, round 26) — against the query's AABB in the carriage's ship frame;
- **a ship's sensors** (finding r6-6): §3.4 admits a sensor box outside the mesh's reach, so sensor queries use their
  own **sensor reach** `ρ_s`, the exact ceiling of the largest distance from the pivot to any sensor box corner, in place
  of `ρ_c`; then each box is tested exactly (§6.2).

**The query's AABB is its own swept box** (finding r10-8), computed per query, never an assumed size: the union of
its shape at the start and at the end of its displacement or span — the capsule (`hc + h + r` above the feet, `r`
across) over the slide's displacement, the probe sphere `r_g` over its span, the capsule over the vertical adjustment, the step-up's tread box (§4.3, finding
r21-6),
the zero-length casts and occupancy tests at one pose, and **the carriage box from `at_offset` to `dest`'s offset (the
whole leg, up to 64 m, §6.3)** for the lift's path and box cast; for a carriage member that is a swept volume, the query box
extended along the carriage's axis by its step for the tick (§4.5). Its half extent `e_q` per axis is what the locality test uses (`B = ρ_c +
e_q` above). **The bounds follow from those boxes** (§9.2's table): every walker-shaped box is under 10.1 m across
(the capsule's height of at most 3.4 m plus the 6.7 m adjustment, the largest span), so `e_q < 2¹³` mm; the lift's
path and box cast have `e_q < 2¹⁹` mm (the carriage, within its vehicle's ±2¹⁸ mm, swept over a leg below 2¹⁶ mm). A member disjoint on any axis contributes
nothing to that query, and its absence decides the query (no hit, not inside, not occupied). A member that passes
overlaps the query's box, so every point the narrow phase rebases lies within the section's admitted extent (±2²⁵ mm at
most) of the member's origin, and the rebase origin (inside the query's box) within `2²⁵ + 2 e_q` of it: **the rebased
offsets of §4.5 are below `2²⁶ + 2²⁰ < 2²⁷` mm** for every query shape, wherever in F4's range the member's frame lies
(a ship flown far from the walker is skipped here before any narrowing). `HullBox::reach` is not used for walkers.

### 4.5 Sweeps

**Broad phase** (`uc-rules/src/broad.rs`, WP-F8's since #107; WP-F7 PR 2 extends it under its §3.4). Static bounding-volume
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
- nodes hold integer AABBs (`i32` mm: every admitted section fits, §3.4); a node with more than 8 triangles splits at
  the median of its triangles ordered by the integer centroid (the vertex sum) along the node's longest axis (ties to
  the lower axis), then by `(object, endpoint, triangle)`, so every leaf holds 4 to 8 triangles;
- **a separately bounded index, for the whole forest** (findings r9-1, r10-9). The trees are partitioned before
  splitting (section, grid, each carriage), so some are small or empty. **An empty partition has no tree** (its slot in
  the section's tree table is empty and every query of it returns nothing; 0 bytes). A tree over `1 ≤ m ≤ 8` triangles
  is one leaf: one 32-byte node and `m` 4-byte indices. A tree over `m > 8` has leaves of 4 to 8, so at most `m ÷ 4`
  leaves and fewer than `m ÷ 2` nodes: `< 20 m` bytes. Every non-empty tree therefore takes **at most `20 m + 32`
  bytes** (a one-triangle tree's 36 bytes included), depth at most `⌈log₂(m ÷ 4)⌉ + 1 ≤ 23`, and **the forest at most
  `20 N + 32 T` bytes**, `N` the bundle's contact triangles (both aperture endpoints counted) and `T` its non-empty
  trees (the leaves' indices decode through one table per section, counted on top: `8 (O_s + 1) + 4 ⌈N_s ÷ 16⌉`
  bytes for a section of `O_s` object endpoints and `N_s` triangles, note i34): at most 2 + 16 per vehicle section (section, grid, one per lift's carriage, §3.4) and 2 per environment
  section. The admitted counts bound it — a vehicle section `2²⁰` triangles (21.0 MB + 576 bytes), an environment `2²⁴`
  (336 MB + 64 bytes) — and the measured packs give 94.6 MB for Green Glade's exterior and **104.1 MB for the whole
  `phase1_clearance` bundle** (§3.4's table; `T ≤ 42` adds 1,344 bytes; the round-8 bound of `2n` nodes, 68 bytes per
  triangle, would have been 353 MB). The index is built once at session creation by PR 2's `broad.rs` (its time and
  memory measured against `20 N + 32 T` in §10 PR 2) and is outcome-neutral. **No spatial partition is needed**: a cell grid with local
  coordinates was weighed and rejected — the large exterior's precision is already local (each query rebases on the
  walker's start, and a triangle reaches the narrow phase only by overlapping the query's box, so offsets stay below
  2²⁷ mm with an error far under `E`, §4.4), its node bounds fit `i32` mm, and the memory bound is the per-triangle one above;
  cells would add duplication or a large-triangle list (157,354 of the exterior's triangles span more than a 65.5 m
  cell, the largest 560 m) for no gain. The broad phase is shared with F7, which needs the same exterior;
- a query returns every eligible triangle whose AABB meets the query AABB, in `(object, endpoint, triangle)` order.
**Tests**: every query of the trees against a brute-force scan; and the **complete contact query** (members, locality,
trees, filters, carriage transforms) against a brute-force query over every triangle of every member, for walkers on
the C2's open rear ramp beyond its hull box, beside a door in each state, on and under the carriage at the displaced
ground stop, **through the vacated gate position at the rest stop with the carriage displaced** (no ghost gate), and on
random and adversarial sections (one huge triangle, degenerate, coincident); **sensor occupancy** against brute force
for a sensor box outside the mesh's contact reach.

**The precision the motor needs, and the cast decision** (rounds 8–9). Walking needs sub-millimetre geometry: the skin
is 1 mm, the clearance guarantee below is stated to 0.5 mm, and nothing the game or an observer sees resolves less. The
narrow phase is designed to a **tolerance contract** stated in **distances**, with F4's two reviewed devices (WP-F4 §6,
`hull.rs`): binary64 from rebased integers with a proved **distance** error bound, every decision taken with a margin
larger than that bound; and **every committed pose re-checked as the next tick will classify it, with the last clear
pose as the fallback**. The closed-form features below only **nominate** a hit time; no bound on the error of a time is
claimed (round 9's witness shows a near-tangent root moving 3.5 · 10⁻⁵ mm along the ray), and none is needed, because
the contract's clauses are distances checked at the reported time and the commit check (below) makes the clearance
guarantee unconditional. Conservative advancement itself is built for F4's rotating box and samples its motion; the
walker's capsule only translates, and its convex segment–triangle distance has closed forms that cost a fraction of an
advancement loop at 1,000 walkers × 25 µs (§10). Removed in round 8: the exact `I512` predicates, uncertainty bands,
certified entries, interval-end certification, exact finite-cylinder membership.

- **The distance error bound.** After locality (§4.4), every point a query uses lies within `2²⁷` mm of the rebase
  origin (a triangle that passes locality overlaps the query's own swept box, no admitted section extends beyond
  ±2²⁵ mm, §3.4, and no query's box exceeds `2²⁰` mm across, §4.4 — the lift's 64 m box cast included, finding r10-8);
  radii are at least **62.5 mm** (the ground probe's sphere, the least admitted spread ÷ 2; every capsule is at least
  150 mm), and a half-segment is either **0** (the probe sphere, with its own feature set below) or at least 25 mm, so
  no in-feature coordinate divides by a half-segment that can vanish (finding r21-8). Every distance and in-feature coordinate is a linear
  form or a projection (no `|w|² − (w·e)²/(e·e)` cancellation), so **its evaluation error is below `E = 10⁻⁵` mm**
  (operation counts × `2⁻⁵³` × `2²⁷` mm ≈ 2 · 10⁻⁷ mm, with a fiftyfold margin; the derivation is the module header's
  and is tested at the bounds; the lift's box cast, exact since round 39, §6.3, needs none of it). The bound concerns distances at a given time, not times: the displacement's length enters
  no distance error (the cast's relative displacement is below 3.3 m, the ground probe's span below 5.7 m, the vertical
  adjustment below 6.7 m, §9.2, and none is part of `E`; the lift's box cast is exact integer arithmetic, §6.3).
- **The hit tolerance** `δ_h = 10⁻³` mm (Declared, 100 × `E`). Every feature is tested with the **inflated radius**
  `r_h = r + δ_h`.
- **The contract** (what the oracle checks), with `D(t)` the exact distance between the segment at time `t` and the
  triangle and `D_min` its minimum over `[0, 1]`:
  1. if `D_min ≤ r`, a hit is reported;
  2. if `D_min > r + 2δ_h`, no hit is reported (between, either is correct);
  3. at a reported time `t`: `r < D(t) ≤ r + 2δ_h`;
  4. before it, nothing nearer than `r`: `D(s) > r` for every `s ∈ [0, t]`.
- **The reported time comes from a bracket on distances, never from the root formula** (finding r9-7). The closed-form
  features nominate: a triangle is a hit when some feature's computed minimum is at most `r_h` within `[0, 1]`, and its
  nominated time is the feature's root. The earliest nomination is then **bracketed**: bisection on `[0, t_m]` with the
  predicate `P(s)`: computed `D(s) ≤ r + δ_h` (`D` the whole segment–triangle distance, never one feature's), starting
  from `P(0)` false (a swept triangle starts beyond `r + 2δ_h`, below) and **`P(t_m)` verified true**, for 48 halvings;
  the reported time is the bracket's **lower** end `lo`. **The upper end `t_m` is a verified point** (finding r10-2: a
  finite feature's infinite-line closest approach can lie past the feature's end, where `D` is far larger — review
  r10's 510 mm edge, whose line approach clamps to `t = 1` at 593.57 mm). It is taken, in order, as:
  1. the nominating feature's closest approach **within its valid interval** — the `t ∈ [0, 1]` where its in-feature
     coordinates are valid (barycentric coordinates, a parallelogram's or a cylinder's axial parameter; each is linear
     in `t` under a translation, so the set is an interval containing the root) — where the feature's distance is the
     segment's distance to that feature, so `D ≤` it; used when `P` holds there;
  2. otherwise the **minimiser of the whole segment–triangle distance** over `[0, 1]`, found as `contact.rs`'s cast
     finds it (`capsule`, `contact.rs:93`: bisection on the sign of `d · ∇D`, here 48 halvings): used when `P` holds
     there;
  3. otherwise the nomination is **dropped** (no hit from that triangle): the computed minimum exceeds `r + δ_h`, so the
     exact `D_min > r + δ_h − E − 2⁻⁴⁸ |d| > r`, and clause 1 asks nothing.
  Any other nomination whose computed `D(lo) ≤ r + δ_h` is bracketed likewise, and the least `lo` wins (usually one
  bracket per sweep). The
  clauses follow from distance bounds alone: `¬P(lo)` gives `D(lo) > r + δ_h − E > r`; `P(hi)` and `hi − lo ≤ 2⁻⁴⁸`
  give `D(lo) ≤ r + δ_h + E + 2⁻⁴⁸ · |d| ≤ r + 2δ_h` (clause 3, `|d|` < 64 m for every cast); `D` is convex along a
  translation, so either `lo` precedes the exact minimiser — `D` decreasing on `[0, lo]`, clause 4 — or the computed
  distance stayed above `r + δ_h` at a point past it, which makes `D_min > r + δ_h − 2E > r` (clause 4 again); clause
  1 because a triangle with `D_min ≤ r` has a feature whose computed minimum is at most `r + E < r_h` (the features
  cover the Minkowski sum, and their boundaries overlap, next item), and step 2's minimiser then has computed
  `D ≤ r + E + 2⁻⁴⁸ |d| < r + δ_h`, so a nomination with `D_min ≤ r` is never dropped; clause 2 because a nomination
  needs a computed minimum `≤ r_h`, so an exact one `≤ r + δ_h + E`.
- **Boundaries between features overlap by more than the error.** A point misjudged by `η ≤ E` across a feature's
  boundary (a planar feature's barycentric edge, a parallelogram's edge, a cylinder's axial end) lies within
  `√(r² + η²) ≤ r + η²/(2r) < r + δ_h` of the neighbouring feature, so the neighbour, tested with `r_h`, nominates the
  hit; at the least radius, 62.5 mm, `η²/(2r) ≤ 10⁻¹⁰ ÷ 125` mm, so the overlap holds for the probe sphere as for every
  capsule, and the touching normal stays defined (`δ ≥ r − 0.5 mm ≥ 62 mm`). No hit is lost to a binary64 inclusion test (review r8's face-interior witness, round 7's finite-cylinder tangent
  and endpoint hit at `t = 1` are instances).

**Narrow phase** (`contact::capsule_cast`, new; the probe sphere is the case `h = 0`, with its own feature set below).
A capsule (segment `c ± û h`,
radius `r`) translating by `d` is the ray `c + t d` against `M = triangle ⊕ segment ⊕ ball(r_h)`, covered by these
features, each tested **on both of its sides**, in this fixed order:
1. **Planar features.** If the axis is not in the triangle's plane (`|û · n̂| > 10⁻⁹`): the two triangle copies at
   `± û h`, each offset by `± r_h n̂` (four planes), valid inside the closed copy (barycentric coordinates ≥ 0). If it
   is (an upright capsule and a vertical wall): `triangle ⊕ segment` is a planar convex hexagon `H = conv{vᵢ ± û h}`,
   tested as the two planes `H ± r_h n̂`, valid inside `H` (point-in-convex-polygon). A nearly coplanar axis taken
   either way gives the same hits within the contract: the thin swept triangle's sides are the parallelograms of item 2.
2. The three parallelograms `edge ⊕ [−û h, û h]` (skipped when the edge is parallel to `û`), each offset by `± r_h`
   along its normal, valid inside the closed parallelogram.
3. The six edge copies (`edge ± û h`) and three vertex segments (`vertex ⊕ [−û h, û h]`) as finite cylinders of radius
   `r_h`, by closest approach: `w`, `e` the ray origin and direction relative to the axis with the axis component
   removed (a projection), `t_c = −(w · e) ÷ (e · e)`, `m = |w + t_c e|`; a hit when `m ≤ r_h`, at
   `t_c − √((r_h² − m²) ÷ (e · e))` (`libm::sqrt`, the radicand clamped at 0), valid when that root's axial parameter
   lies in `[0, 1]` and the root in `[0, 1]`.
4. The six vertex copies (`vertex ± û h`) as spheres of radius `r_h`, likewise.

**The sphere case, `h = 0`** (the ground probe; finding r21-8). With no segment the side parallelograms have zero area
and the vertex segments zero length, so their in-feature coordinates are undefined; the probe sphere is **not** run
through the capsule's list with `h` set to 0 but through its own reduced set, `M = triangle ⊕ ball(r_h)`, in this
order: (1) **two offset faces**, the triangle's plane offset by `± r_h n̂`, valid inside the closed triangle
(barycentric coordinates ≥ 0); (2) **three finite edge cylinders** of radius `r_h`, by the closest approach of item 3
with the edge as the axis, valid when the root's axial parameter lies in `[0, 1]`; (3) **three vertex spheres** of
radius `r_h`. These cover the Minkowski sum with overlapping boundaries (the argument above, at `r` ≥ 62.5 mm), the
bracket's `D` is the point–triangle distance, and the start classes, the contract and the oracle apply unchanged.

The earliest valid `t` wins; equal `t` within a triangle keep the earlier feature; across triangles and members, the
earlier `(member, object, endpoint, triangle)`, then the face ordinal of a swept prism's face (§4.5, finding r27-6). The normal is the feature's (the plane's offset direction, or the unit
radial direction from the cylinder axis or sphere centre to the hit), in ppm (F8-8). Degenerate triangles (zero integer
normal) are dropped at load.

**The capsule's axis, defined once** (finding r8-12). In the walker's own frame the axis is exactly +Z. In another
member's frame it is the walker frame's +Z carried through the links as a ppm vector (F8-7) and **normalised in binary64**
to `û`; the segment's ends are `c ± û h` computed once per query, and the broad phase (whose query AABB is enlarged by
1 mm), the cast, the clearance and occupancy predicates and the oracle all use those two ends (the oracle takes them as
exact rational inputs). The unnormalised ppm vector would move an end by up to 0.155 µm at `h` = 300 mm — inside the
contract, but one definition removes the ambiguity. **Walkability never uses `û`** (finding r33-2): its angle test
has a 10⁻⁹ rad band, which the ppm rounding exceeds, so it uses the full-precision up direction `ẑ_m` (§4.6).

**Contact at the start** (Declared; findings r2-5, r3-12, r8-7, r9-4). At a sweep's start each triangle within
`r + 2δ_h` of the segment is classed by its computed distance `δ`, and **neither class is swept**:
- **penetrated**, `δ < r − 0.5 mm` (deeper than half the skin): it joins the **overlap set** and is left out, whatever
  the motion, so a walker inside a closed door's slab, under a carriage that moved onto it, or placed into geometry can
  always leave (and can pass through what it penetrates, §12);
- **touching**, `r − 0.5 mm ≤ δ ≤ r + 2δ_h`: its normal `n` is the unit direction from the triangle's closest point to
  the segment's (defined, since `δ ≥ 62 mm` for the probe sphere and `δ ≥ 149.5 mm` for a capsule), independent of the
  motion. **It blocks (a hit at `t = 0`) when the inward displacement exceeds the clearance available**, that is,
  exactly when the **contact predicate** fails. **The contact predicate, defined once** (finding r21-1): for a contact
  `j` with unit normal `n_j` (from the triangle toward the segment), allowance `a_j` and a member-relative displacement
  `y`, both in one frame — the member's for the touching rule and `F`, the walker's (the normal carried there) for the
  continuous response —
  **`adm_j(y) ⇔ −dot(y, n_j) ≤ a_j`** — inward motion beyond the allowance fails it, tangent and outward motion pass,
  equality included. The touching rule blocks when `adm_j(d_rel)` fails; the response's contact constraint is
  `adm_j` of the remainder (below); `F` applies it to the lattice response carried into the member,
  `−dot(carry_j(x′) − ρ_j ê_j, n_j) ≤ a_j`; and the next sweep's touching rule is the same predicate on the same carried
  value. Here the allowance is **`a = max(0, δ − (r −
  0.25 mm))`**, a distance in millimetres, used by the lattice predicates **in the response's units** (finding
  r29-k5): `a_j = ⌊a × 3,600,000⌋` s-units for the displacement (toward zero, so never more lenient than the
  distance), and the same integer read as v-units for the velocity (the inward speed that would use the allowance in
  one tick), computed once per contact from the binary64 `δ` (at least 0.25 mm for a tangent start, less after earlier inward steps, and **never negative**, finding
  r10-7). So **non-deepening motion is always admitted** — tangential (`d · n = 0`) or outward (`d · n > 0`) from any
  touching start, the band `r − 0.5 mm ≤ δ < r − 0.25 mm` that `Place`, a closing door or a carriage can leave included
  — and inward motion is admitted only down to `r − 0.25 mm`. Since the distance from a moving segment to a
  convex triangle is convex in the displacement, `D(after) ≥ δ + d · n ≥ min(δ, r − 0.25 mm) ≥ r − 0.5 mm` whenever the
  move proceeds, and along the whole move, so a touching triangle can never be crossed into the penetrated class by
  moves it does not block, and a walker in the lower band keeps or increases its distance: review r9's capsule
  tangent to a wall moving 1,000 mm along it and 0.6 mm inward is blocked (`0.6 > 0.25`), slides along the wall and ends
  tangent; repeated 0.2 mm inward steps from a tangent start stop above `r − 0.25 mm`; review r10's capsule at
  `δ = r − 0.4 mm` travels tangentially in full (the round-9 allowance of −0.15 mm blocked it at `t = 0` and the slide,
  which leaves a tangent remainder unchanged, discarded it in every iteration) and leaves in 0.1 mm outward steps.
- **covered** (impl PR 2, brief note i26): a touching contact is a **face contact** when its normal is within a sine of
  10⁻⁶ of its triangle's face normal (the closest-point direction perpendicular to the plane). Every other triangle of
  the same query that lies in a face contact's plane — each of its vertices within 1 µm of it, binary64 in the rebased
  frame — and is neither penetrated nor itself a face contact is **covered**: it is neither swept nor a contact of its
  own (no touching rule, no constraint in `F`). Its distance to the segment is at least the plane's less 1 µm, which the
  face contact's predicate keeps at or above `min(δ, r − 0.25 mm)`, so a covered triangle can never be entered (and
  the commit check still classes it at the committed pose). This is a triangulated wall's other triangles across its
  seams: without the rule a walker in the lower touching band met each seam's edge as a swept hit at `D = r` (or as a
  touching edge contact) whose normal opposed its travel, and was slowed at every seam and stopped between two such
  walls `2r` apart. The rule depends only on the set of face contacts, not on the triangles' order, and removes
  constraints only where a face contact already imposes the same plane's.
Every swept triangle therefore starts farther than `r + 2δ_h − E > r + δ_h` from the segment, so the bracket's `P(0)` is
false and **every reported time is positive** (finding r8-7: a sphere already within the tolerance of a vertex and
moving away is touching and not blocked). A walker with a penetrated triangle at its stage-5 start is counted
(`walk_overlaps`), whether or not it then sweeps (step 0 of collide and slide, finding r12-6).

**The commit check** (finding r9-4; F4's re-check of every committed pose, reused). Every pose the motor commits — the
end of collide and slide, the vertical adjustment, a stance change, a relocation (§5.2) — is classified as the next
tick will classify it (the start-contact classes above, at the committed pose, against geometry at the tick's end). A
triangle newly in the penetrated class (not in the overlap set before the move) refuses the commit: the motor falls
back to the last committed clear pose of the tick (the previous slide iteration's end, `f₁` before the adjustment, the
pose before a stance change or relocation), with the velocity component toward that triangle removed (F8-10), and
counts it (`walk_blocked`). So "no triangle outside the overlap set closer than `r − 0.5 mm` after every tick" is
checked, not inferred.

**When a carriage leaves no clear pose: the pinch** (finding r10-1, Declared). Static geometry and quasi-static ships
(below) cannot invalidate a fallback: each fallback pose is the end of a sweep against them at their end-of-tick pose.
A **carriage** can: it keeps moving after the walker's last clear pose, and a walker held against a floor (or any
non-carriage triangle) cannot move with it. So the commit check treats the two kinds apart: (1) a newly penetrated
**non-carriage** triangle refuses the commit and falls back as above; (2) at the pose that survives (1), a newly
penetrated **carriage** triangle is not a refusal — every fallback of the tick predates the carriage's later motion,
so none is known clear of it, and the slide already met the static geometry that held the walker — so the walker is
**pinched**: that carriage triangle joins the overlap set (next tick's start classification puts it
in the penetrated class, so the walker can leave, §12), the walker keeps the pose, never one inside a non-carriage
triangle, and the tick is counted in `walk_overlaps`. The carriage never stops for a walker (§6.3: its departure check
keeps the path clear of walkers when the leg starts; one that enters the path later can be pinched).

**When an endpoint activates on a walker** (finding r11-3, Declared). An aperture's collision can change after a
walker's stage 5 has committed against the old one: at stage 6 (a sensor window opening a zero-duration door, a deferral
clearing), and between ticks (a clip ending, read at the next stage 5). A hinged door opening onto a walker standing in
its swing is the case: the walker finished stage 5 clear of the closed leaf, and the open leaf now lies through it.
**Openings are not deferred** — deferral is for closes, which must not trap a walker; deferring an opening would hold a
sensor door shut against the walker it opened for. Instead the activation is **classified and counted when it takes
effect**: at the end of stage 6, for every aperture whose collision for the published tick differs from the one the
walkers' stage 5 read, each walker whose capsule is within `r − 0.5 mm` of a newly in-force triangle (after locality,
under the contract) is counted once in `walk_overlaps`; a clip ending between ticks is counted by the next stage 5's start
classification, which runs even for a walker that does not move (finding r12-6), as any penetrated start triangle is. The walker is not moved. At its next sweep start those triangles
are in the penetrated class — the overlap set — so it walks out through the leaf (§12), and no pose it then commits is
closer to any other triangle. The publication of that tick shows the open collision (`collision_open = 1`) with the
walker where it stood, and restore accepts it (restore checks no walker's clearance).

**When a ship arrives beside a walker** (finding r23-5, Declared). Stage 6 can also change a walker's **contact set**
after its stage 5 committed: F6 reparents a ship arriving on its leg's last tick into the walker's frame (or its
parent), and an F5 body crossing can move a ship into it, so that ship becomes a new member (§4.4's item 2 or 3) whose
hull the walker never swept against. **It is counted on arrival**, like an activation: after stage 6's crossings, for
**every** walker, each member of its contact set for the published tick that was not among **the members its last
clearance check tested** is tested — that check being the walker's last successful **destination-clearance check**
in this stage 6 (§5.2: a relocation tests the capsule against the destination frame's contact set as it stood then),
or its stage-5 commit check if it did not relocate (finding r24-2: F5 crosses bodies in persistent-id order, so a
lower-id walker can exit a body frame into its parent, pass destination clearance, and then a higher-id ship exit a
sibling body frame into that parent with its hull through the walker; round 23 excluded every walker that had
relocated, and the overlap went uncounted until the next tick). A member present then is compared as a member, not by
pose: a ship that moved after that check without changing membership is a quasi-static member already met at the next
stage 5. The member is tested, and a walker within `r − 0.5 mm` of one of its triangles (after locality,
under the contract) is counted once in `walk_overlaps` on that tick. The walker is not moved; if its axis is inside the
ship's grid, §5.2's crossing (which reads the post-arrival link) has already entered it, and the hull is then not a
member; outside the grid it keeps its frame and membership. At its next stage 5 those triangles are in the penetrated
class — counted again by that start classification, as any penetrated start is — so it walks out (§12), and no pose it
then commits is closer to any other triangle. Restore accepts the tick (it checks no walker's clearance).

**The end-of-tick guarantee, stated exactly**: after every tick, against the poses, aperture collisions and contact
set **its own stage 5 used**, no non-carriage triangle outside the overlap set is closer than `r − 0.5 mm` to a
walker. Three things, all counted in `walk_overlaps`, can put a triangle closer after that: a carriage that keeps
moving (the pinch), an aperture endpoint that activates later (above) and a ship that joins the contact set at stage 6
(above; finding r23-5). A carriage triangle is that close only after a counted pinch, an aperture triangle only after a
counted activation, an arriving ship's only after a counted arrival; at the next sweep start each is in the overlap set
(or, within the touching band, under the touching rule).

**Coordinates.** Each query, after locality (§4.4), rebases on the start's floor millimetre in the member's frame:
points `p − o` exact in `i64` then `f64` (`|p − o| < 2²⁷` mm for every query shape, §4.4), the start remainder `rem ÷ 3,600,000` and
`d ÷ 3,600,000` (one IEEE division each). Only `t`, the normal and — for the step-up — **the contact point, in the member's local coordinates** (quantised to
s-units there; finding r19-4) leave a query.

**Collide and slide: the transport, then the walker's own move** (restated in round 26 by the coordinator's decision:
no member pushes a walker in Phase 1; Declared). **Every member is met with the walker's motion relative to it**
(finding r10-1), and **this section is the carriage's one contract** (finding r11-5: §6.3 and the register tables defer
to it). Everything is in the walker's frame. **All of it is integer lattice arithmetic** (s-units along each frame
axis, which are v-units per tick); binary64 enters only through hit times and normals, each quantised once.
- **The geometry of a tick** (Phase A's geometry). Static geometry and quasi-static ships at their end poses (a ship's
  whole tick's motion, rotation included, is applied before stage 5 — Declared — so a ship that moved onto the walker
  is a start penetration or touch); the support's own carriage, when the walker stands on one, at its end offset; and
  **every other carriage as its whole swept volume for the tick** (finding r26-2's decision): the union of its
  triangles over its offsets from its offset before stage 4's settling to its end offset, along its axis — each triangle
  `T` contributes the prism `T ⊕ [0, w ê]` (`w` the row's `disp`), whose boundary is `T` at both offsets and the three
  side parallelograms (each two triangles; a side parallel to `ê` is degenerate and dropped), tested by §4.5's narrow
  phase as ordinary triangles, queried through the carriage's tree with the query's box extended along `ê` by `|w|`.
  **The prism's faces have identities** (finding r27-6): each face is keyed `(member, object, endpoint, triangle, face)`,
  the transient **face ordinal** after the authored key: `0` the **start cap** (`T` at the offset before settling), `1`
  the **end cap** (`T` at the end offset — **the physical triangle**), and for each edge `k = 0, 1, 2` from vertex `v_k` to
  `v_{k+1}` (indices mod 3, the authored order) the side parallelogram split by **the diagonal from `v_k` to
  `v_{k+1} + w ê`** into `2 + 2k` = `(v_k, v_{k+1}, v_{k+1} + w ê)` and `3 + 2k` = `(v_k, v_{k+1} + w ê, v_k + w ê)` (a
  degenerate side keeps its ordinals unused). **Zero travel** (`w = 0`): the volume is the triangle itself — face `1`
  alone, no caps or sides. Ties between faces at equal `t` go to the lower full key, so the face ordinal breaks ties
  within one authored triangle; **the overlap set holds faces, never authored triangles**, so a start-cap overlap
  exempts face `0` only, and the end cap and the sides are still met; and at the end-pose commit check, which tests
  physical triangles, an authored carriage triangle is exempt only when **its face `1`** is in the overlap set. Faces
  other than `1` exist only within the tick and are never recorded (no support, contact point or checkpoint names one).
  The capsule's diameter (at least 300 mm) exceeds every admitted carriage step (166.7 mm), so it cannot lie inside a
  prism without coming within `r` of its boundary: meeting the volume is meeting its boundary. **The walker can never
  move into space a carriage occupies at any time in the tick.**
- **The transport** (grounded law; finding r26-1). The support's transport `v_sup` of the feet (§4.3 step 0) is swept
  first, from the starting feet, against **the transport's geometry** — the tick's geometry less **the support's rigid
  part**, the geometry that **shares the support triangle's rigid motion this tick** (findings r28-3, r29-2, r30-4): the
  support's member (the ship, or the static section) restricted to the parts whose step `w ê` this tick equals the
  support's own — its non-carriage geometry and every parked carriage (`w = 0`) when the support is non-carriage geometry
  or a parked carriage, and the carriages stepping exactly as the support does when the support is a moving carriage. So
  the rule holds in both directions: a walker on the ship's deck and a parked lift wall behind it, or a walker on the
  parked lift and a fixed ship wall behind it, carried forward together by the ship, keep their 40 mm. **Every other
  carriage stays an obstacle** — a carriage of the supporting ship stepping differently included, as its swept volume in the ship's frame at the ship's end pose — less the
  overlap set, after its own start classification (step 0 below). No hit: the feet are carried in full. A hit: the transport **stops at the
  skin** (backed off as in step 3 below), and the rider keeps the rest of its support's motion as a **declared lag** —
  its feet no longer at the support point; the ground step decides the rest (§4.6). So the rider of a lift rising into
  a fixed ceiling stops a skin under it while the deck rises past its feet, and a walker on a ship's ramp outside its
  grid, carried toward a hangar wall, stops a skin short of the wall.
0. **The start classification always runs first, for each stage against the geometry that stage sweeps** (findings
   r12-6, r27-1): **the transport's** at the starting feet against the transport's geometry (which excludes only
   the support's rigid part), and **Phase A's** at the feet the transport actually reached against the tick's
   geometry, the rider's own carriage at its end offset; under the airborne law there is no transport and only Phase A's,
   at the starting feet. A triangle penetrated in either joins the overlap set, and a walker with any — a swept volume's
   boundary included — is counted in `walk_overlaps` for this tick (once per walker-tick). So a rider of a cabin
   descending 100 mm with a ceiling 40 mm above its head on the same carriage is never compared, before its transport,
   with the lowered ceiling (round 26 found it 60 mm "inside" and counted a clear ride): the transport ignores its own
   carriage, and Phase A meets the ceiling 40 mm above the carried head. So a stationary walker in zero gravity, with no carriage, beside a door whose opening clip ended between
   ticks (no sweep, no probe, and a stage-6 check that sees the same endpoint stage 5 used) is still counted, on the
   tick the open leaf first lies through it; and so is a walker that a carriage will reach this tick (below).

**Phase A — the walker's own move** (at most 4 iterations). The remaining displacement `d_i` (`d_0` the walker's own
move: under the grounded law its support-relative tangent move `vel − v_sup`, from the transported feet; under the
airborne law `vel`) is swept against the tick's geometry less the overlap set. Nothing in it moves, so every constraint
is a frozen one.
1. **Stop** when `d_i = 0`.
2. No hit: move by `d_i`; Phase A ends.
3. A hit at `t` with normal `n̂`: back off **along the normal's projection of the motion**:
   `t' = max(0, t − 1 mm ÷ (|d_i| · max(|d̂_i · n̂|, 10⁻³)))`. **The integer split** (F8-9): the walker moves
   `m = ⌊t' · d_i⌋` per axis toward zero. **The split's rounding allowance** (finding r22-3): the components sum
   exactly, but per-axis flooring makes `m` and the remainder non-collinear; with `m = t′ d_i − f`, `f` the per-axis
   fractions (each in `[0, 1)` toward zero), `|m| + |d_i − m| ≤ |d_i| + 2|f| < |d_i| + 2√3` s-units.
4. **Slide**: the remainder `x = d_i − m` is answered by the bounded problem below (F8-10), every constraint frozen, and
   under the grounded law with the **support-plane equality face** `h(y) = h(y_d)` (§4.3) — no lift from anything.
   **The velocity is solved for the same quantity as the displacement** (finding r27-2): under the grounded law the
   **support-relative velocity** `u = vel − v_sup` (on the takeoff tick including the jump's `v_j`), against the same
   frozen constraints and the support-plane equality. **`u` is Phase A's own variable** (finding r28-1): it starts as
   `vel − v_sup` (with the jump's `v_j` on a takeoff tick), each response replaces it with the velocity solve's `u′`,
   and **every exit of Phase A** — the no-hit exit (step 2), `d_i = 0` (step 1), the end of four iterations, a committed
   or rejected step-up, a takeoff tick — finalises the stored velocity once, **recomposed** as `vel′ = u + v_T`, never
   leaving the velocity formed before the sweep (round 27 recomposed only in the slide step, so a jump beside a wall
   that stopped a 60 mm carry after 39 mm took the no-hit exit and kept 60), `v_T` **the transport actually achieved** this tick (`v_sup` when the transport was clear, what it reached when it
   stopped at the skin); the per-axis ±6 · 10⁹ limits apply to that recomposed `vel′`, as the shifted faces
   `−6 · 10⁹ − v_T,k ≤ u_k ≤ 6 · 10⁹ − v_T,k` of the support-relative solve (each contains 0, `|v_T,k| ≤ 6 · 10⁸`); on
   an exit without a solve the recomposed `vel′` is saturated per axis (the airborne rule; a grounded walker's ground
   step then replaces it with its fitted tangent). So a
   rider walking 30 mm a tick into the full-height front wall of its own carriage advancing 60 mm a tick keeps
   `u′_x = 0` and publishes the carriage's 60 mm a tick (round 26 projected the total 90 against the frozen wall, stored
   0, and the next tick's `vel − v_old` began at −60: a recoil). When the ground step then records a support it
   replaces `vel′` with the tangent velocity on that support plus its `support_vel` (§4.3 step 4), as before; when it
   does not (the walker leaves its support this tick, or jumped), the walker **inherits** `vel′` — after a blocked
   carry the transport it achieved, not the one its support asked; after a takeoff the achieved transport plus its own
   response, the jump's `v_j` included. Under the airborne law the velocity is `vel` itself, solved directly. The first hit in a tick that is a possible step first tries §4.3's **step-up** (rise as far as
   clear up to `g_s`, advance, settle, accepted only onto the blocking obstacle's own tread, every leg against this
   geometry; findings r16-1, r17-2–r17-4, r26-9). **Not on the takeoff tick** (finding r15-8): once `jumped` is set the
   walker has left its support, so that tick's move gets the airborne three-dimensional response (full normals, no
   support plane); a standing jump into a 45° overhang slides along it. Iterate.
   After four iterations the remainder is dropped. Every contact constraint contains `0` (frozen, non-negative
   right-hand sides), so Phase A always has a bounded response (`x′ = 0` at worst) and never pinches, and `F`'s clause
   (iv) keeps every accepted response within the remainder plus 66 s-units (finding r34-a1: the support-plane equality
   alone does not contain `0`, so its projections could lengthen it).
   **A step-up's legs are not slide segments** (finding r27-5): the path bound below (`|d₀| + 280` s-units) covers
   Phase A's ordinary sweeps and slides only; a committed step-up adds its own legs, each bounded by itself — the rise at
   most `g_s`, the advance at most the remainder's support-relative horizontal part (so at most `|d₀|`), and each
   settle's vertical adjustment within §9.2's adjustment bound — and **a successful step-up's settle is the tick's
   ground step**: its probe's candidate is recorded as the support, with its transport and tangent velocity, exactly
   as §4.6 step 4 records one, and §4.3 step 4 does not run again that tick.

**A moving member that reaches the walker is not resolved by pushing** (Declared, Phase 1; pushes are §18's Phase 2
follow-up). A walker that stands, or arrives, in a carriage's swept volume for the tick — after a restore, a `Place`,
or by walking into a lift's path after its departure check — is classified at step 0: the volume's boundary within
`r − 0.5 mm` is penetrated, counted in `walk_overlaps`, and joins the overlap set, so the carriage passes through the
walker, which is not displaced and leaves by the start-penetration rule (§12); within the touching band it is touching
and blocks only inward motion. A carriage triangle newly penetrated at the commit check (the walker can reach one only
through such a start) is the declared **pinch** (above): counted, the triangle joins the overlap set. In Phase 1 the
lift's departure check keeps walkers out of its swept path when a leg starts, its gate and landing doors are closed
while it moves, and a closing door waits for its doorway (§6.2–6.3), so on the C2 automation route and in the clearance
scenario a carriage never reaches a walker (asserted, §10). Round 25's pushes, budget, clamps and release are gone.

**A sustained pinch** (findings r24-3, r25-5, r27-4), with `γ` the deck's height above **the feet the transport
actually reached** (the held feet, §4.3 step 0's `f₀'`), passes through three
phases, each following from the rules above: (a) **transport lag** while the deck stays farther from the body than the
touching band: the transport stops at the ceiling's skin, the deck rises past the feet, `walk_blocked` alone, the deck
the support; (b) **the deck reaching the body**: the deck is the support's own carriage, at its end offset in Phase A's
geometry, so a tick whose deck **ends inside the touching band** (`g − 2δ_h ≤ γ_end ≤ g + 0.5` mm) finds it touching,
uncounted, and the **first tick it ends penetrated** (`γ_end > g + 0.5` mm) is counted in `walk_overlaps` by Phase A's
start classification — at the C2's 58⅓ mm a tick under a 40 mm headroom the deck goes from clear straight to penetrated
across the half-millimetre band, with no touching tick — and every later tick's start classification counts it again
(the deck penetrated, left out); `walk_blocked` is counted on those ticks too while the adjustment stays obstructed; (c)
**support loss** once the probe no longer reaches the deck — its start sphere, `g + 1 mm` above the reference `f_s`
(the held feet after a blocked transport, never the full requested transport: round 26's `f₀ + v_sup` reached about
899⅓ mm above them and kept the support a tick too long), meets planes up to `g + 1 mm + 2 r_g` (+ `2δ_h`) above it, so
at `γ_end > g + 1 mm + 2 r_g` (841 mm for the Player) there is no candidate: `grounded ← 0`, the support cleared, the airborne law from the next tick, and the walker, the deck
left out as penetrated, falls through it (Declared: a carriage passes through a walker it pinches, §12). Each
transition tick follows from `γ` and is derived independently by the test (§10): on a deck stepping exactly
210,000,000 s-units (58⅓ mm) a tick under a 40 mm headroom, the feet held at a height `ĥ` that the cast contract
bounds (finding r28-5): the reported hit leaves the capsule within `(0, 2δ_h]` of the ceiling, so the carry stops in
`[40 mm − 2δ_h, 40 mm)`, the 1 mm backoff (the motion along the normal) and the toward-zero lattice split put
**`ĥ ∈ [39 mm − 2δ_h − 1 s-unit, 39 mm)`**, about 38.998–38.999 mm, not exactly 39; then `γ_end(n) = 58⅓ n − ĥ` mm
after `n` steps — for every `ĥ` in that interval clear through step 10 (at most 544.336 mm), first penetrated at step
11 (more than 602.666 mm), **last supported at step 15** (at most 836.003 mm ≤ 841 mm) and **first without a candidate
at step 16** (more than 894.333 mm), the airborne law from step 17, each with millimetres of margin.

**What this keeps, and what it changes** (Declared). Static clearance is never traded: nothing moves the walker into
static geometry, since only its own move and its support's transport move it, and both are swept. A walker beside, not
on, a moving carriage that reaches it is overlapped and counted, not shoved. A walker cannot follow a receding carriage
into space the carriage occupied during the tick (its swept volume is conservative), so it trails one; no bound on the
trailing distance is claimed (round 25's one-step lag failed under admitted inertia, finding r26-8). A carriage's end
offset is always exactly its row's: no walker ever advances or holds a carriage. **After collide and slide**, the
ground probe and the commit check run **against geometry fixed at the tick's end**, every member at its end pose (the
supports a walker can stand on, and the poses the next tick classifies), while the **vertical adjustment**, a move,
sweeps against Phase A's geometry like the transport and the slide (finding r27-3): every move of the walker in a tick
— the transport, Phase A's slides, a step-up's legs, the adjustment — avoids every carriage's swept volume (review r9's
carriage-mounted ceiling 60 mm above a rider lifted 100 mm, on the rider's own carriage at its end offset, still stops
the 100 mm adjustment at the ceiling).

**The response, one bounded problem** (round 15: findings r11-4, r12-5, r13-4, r13-5, r14-3, r15-1, r15-4 and r15-5
restated together; since round 26 Phase A's only). A block at `t = 0` may come with several touching triangles; a
swept hit adds its own. The response to them is the solution of **one bounded problem**, solved once for the
displacement and once for the velocity, each in the walker's frame:
  - **Contact constraints.** For triangle `j`, every one frozen, the motion must not go inward beyond its allowance:
    `adm_j(x)`, that is `−x · n̂_j ≤ a_j` (`a_j` the touching allowance, 0 for the hit triangle itself), with `n̂_j`
    **the binary64 unit normal the motor computed for that contact** (the touching rule's closest-point direction, the
    feature's normal for a swept hit; never a ppm copy — round 10's ppm projection left review r11's `(1, 2, 0)` wall
    0.0005 mm inward and lost a metre).
  - **No push budget** (retired in round 26 with the pushes). Every contact constraint contains `0`, but under the
    grounded law the support-plane equality `h(y) = h(d)` does not when `h(d) ≠ 0`, so the closest point of a
    working set's faces can lie far from `d` (finding r34-a1: on the walkable plane `z = x/2` F8-20 rounds a one-unit move
    to `d = (1, 0, 1)` s-units, the equality is `2z − x = 1`, and a touching ceiling `1001x − 2000z ≥ 0` that refuses
    `d` meets it at `(1000, 0, 500.5)`, whose rounding `(1000, 0, 500)` passes the contacts and the equality: 1,118
    s-units for a 1.41-unit demand). **So the bound is checked, not assumed**: clause (iv) of `F` below refuses any
    response longer than the demand plus the rounding and fallback allowance, and the claimed bound holds by
    construction: only a lattice rounding (under `√3` s-units) or the fallback's outward step (at most 64
    s-units) can lengthen a response, and over the tick the walker's own moves total at most **`|d₀| + 4 · 66 + 4 · 2√3` s-units** — four
    responses and four splits — **under `|d₀| + 280` s-units** (below 0.08 µm over the move), which §9.2's bounds absorb.
  - **Per-axis velocity limits** (finding r15-4): `|v_k| ≤ 6 · 10⁹` v-units (±100 m/s) for each axis of the stored
    velocity, as faces of the problem, not a clamp afterwards — under the grounded law shifted by the achieved transport
    (above; finding r27-2). Review r15's airborne `(100, 100, 0)` m/s against a zero-allowance wall of normal
    `∝ (−2, 1, 0)` projects, unbounded, to `(60, 120, 0)` (above the limit, which restore refuses), and clamping that
    gives `(60, 100, 0)`, back into the wall; within the limits the solution is `(50, 100, 0)`, which is both. **The six
    limit faces are constraints like the contacts** (finding r21-5): `F` checks all of them, and a face enters the
    working set only when `F` refuses on it — never enumerated otherwise — so review r15's case solves with
    `W` = {the wall, the `+Y` face}.

  **One feasibility predicate, used by every stage** (round 20: findings r19-1, r19-2, r20-1, r20-3 and r20-5
  restated together). Rounds 16–19 each found a stage — ranking, convergence, merging, the fallback — that judged
  feasibility a little differently from the next. Now exactly one predicate decides, and continuous projections only
  **propose**:
  - **`F(x')`, the member-frame lattice check.** An integer `x'` is feasible when (i) **every original contact
    constraint** — never a merged stand-in (finding r20-3: walls `∝ (50000, 1, 0)` and `(50001, 1, 0)` differ by
    `4 · 10⁻¹⁰`, and `(−72000, 3,600,000,000, 0)` s-units is tangent to the first and 1.44 s-units inward on the
    second, so neither represents the other) — passes **in its member's own frame, as the next sweep computes it**
    (finding r19-2): `x'` carried into member `j`'s frame by **F4's integer carry** (F8-7, the very carry the next sweep
    makes) passes **the contact predicate** with **the member-local normal**: `adm_j(carry_j(x′))`, that is
    **`−dot(carry_j(x′), n_j) ≤ a_j`** (finding r21-1: round 20 wrote the dot product without its sign, which admitted
    inward and refused outward motion at a zero-allowance wall — the opposite of the next sweep) — zero normal progress
    allowed, equality included; for an **opposing pair** (`|n̂_A + n̂_B| < 10⁻⁶`, antiparallel walls) within `ε = 3`
    s-units along their common normal, its residual away from the nearer of the two (the smaller computed `δ`; ties to
    the lower canonical key), so neither wall is crept toward; (ii) for the velocity, the six per-axis limit faces
    exactly (shifted by the achieved transport under the grounded law, finding r27-2); (iii) under the grounded law **the support-plane equality** (findings r22-1, r25-1), with `h(v) = v · n̂_S`,
    held to the lattice as **`|h(x′) − h(d)| ≤ 2` s-units for every non-zero response** (finding r29-k3: round 28's
    `min(0, h(d)) ≤ h(x′) ≤ max(0, h(d)) + 2` admitted `h(x′) = 0` for `h(d) = 100`, a response that was not tangent;
    the nearest per-axis rounding of an in-plane point is within `|n̂_S|₁ ≤ √3` s-units of the plane, and on a level
    support every in-plane lattice point is exact); for the velocity likewise, in v-units. **`x′ = 0` is not admitted
    through clause (iii)**: it is the loop's explicit blocked response (step 5), which passes (i), (ii) and (iv) because every
    constraint is frozen; (iv) **non-lengthening** (finding r34-a1): `x′ · x′ ≤ (⌈|x|⌉ + 66)²`, exact in `i128`,
    `⌈|x|⌉` the integer square root of `x · x` rounded up and `x` the demanded remainder (for the velocity, the demanded
    velocity, in v-units) — 66 the rounding's `√3` and the fallback's 64 rounded up. A candidate refused by (iv)
    alone has no violated constraint to add to `W`, so step 2 does not apply: the loop goes on to step 3, and a
    fallback whose `F` refusals are (iv)'s alone has no direction and is skipped (step 5). The fallback's direction `u` is, under the grounded law, projected into the support plane
    before its steps, so the fallback never leaves the plane by more than the rounding. A rotated member's carry rounds per
    component, so a walker-frame dot product can approve what the member-frame sweep blocks: review r19's ship parked
    at yaw 60°, a zero-allowance wall of ship-local normal `∝ (1, 2, 0)`, and `(3, 2, 3,600,000,000)` s-units — before
    rounding the ship-local XY part is about `(3.232, −1.598)` (outward), F4's carry gives `(3, −2)` (inward, dot `−1`);
    `F` refuses it.
  - **Proposals, continuous.** For a working set `W` of constraints — contacts and, for the velocity, the limit faces
    `F` has refused on (above) — the candidates approximate the closest point to `d` (or `vel`) in the intersection of
    `W`'s half-spaces, **found by enumerating faces, with no multipliers** (finding r16-2). The optimum lies in the
    relative interior of some face, so the candidates are, for every set `A` of at most three of `W`'s members taken as
    equalities (the empty set included; **pruned**: a set holding both limit faces of one axis is inconsistent and
    skipped, and dependent normals reduce `A`; under the grounded law **the support-plane equality face** is in `W` from
    the first round and in every `A`: it never leaves `W`, and `A` holds it and at most two others), `q_A`, the closest
    point of the affine set `aff(A)` to `d` (a least-squares solve on `A`'s normals). **The candidate list** of `W`
    holds every candidate that satisfies `W` within `E`, by distance to `d`, ties to the earlier `A` in canonical key
    order. Its first entry is the **proposal** `p_W`, with face set `A(p_W)`. Candidates are only proposals: nothing is
    accepted unless `F` accepts a lattice point. (Rounds 16–25's budget ball and its ball-active and ball-missed
    candidates, with the exact tangency residual, served only constraints that moved; they are retired with the
    pushes.)
  - **The loop** — ranking, convergence and the fallback all by `F` — starting from `W` empty (with the support-plane
    face under the grounded law), at most **32 rounds**:
    1. **Round** `p_W` to its eight per-axis floor/ceiling roundings and **rank them by distance to `d`** (ties by axis
       order x, y, z, floor before ceiling). The first that passes `F` is the response: **converged**.
    2. Otherwise, if `F` refuses the nearest rounding on a constraint **not in `W`** (a contact, or for the velocity a
       limit face), the one it violates most **among those outside `W`** (in its member frame, in s-units — v-units —
       along its normal; ties to the lower canonical key, every contact before the limit faces, those in axis order,
       `+` before `−`) **joins `W`**, every member of `W` outside `A(p_W)` leaves it (so `W` holds at most four:
       `A(p_W)` has at most three), and the round repeats — **unless that working set was already formed in this solve**
       (as a set of faces; the starting `W` counts): a repeat would cycle, so `W` stays as it is and the round goes on to
       step 3 (note i37; Astra r5 of PR #107, finding 4). Review r18's walls `x ≥ 0`, `y ≥ 0` with
       `d = (−12, −8, Z)` units: `{x}` forms, then `{y}` (the demand stays the proposal within `E` with an empty `A`, so
       `x` leaves), and `{x}` again is a repeat: step 3 on `{x}` and the fallback give `(0, 3, Z)`, the metre along Z
       kept. Astra's walls `∝ (3, 4, 0)` and `(−299, −400, 0)` with `d = (−200, −44, Z)`: the second wall joins while the
       first is in `A(p_W)`, and `(0, 0, Z)` passes in round three (selecting the most violated face overall returned
       zero there, the first wall already in `W`).
    3. Otherwise — every constraint `F` refuses is already in `W`: a rounding or carry artefact — **the other
       candidates** (finding r21-2): the rest of `W`'s candidate list, in its order, each with its eight roundings
       ranked by distance to `d`; the first that passes `F` is the response.
    4. None: the **fallback** — `p_W` moved by `k = 1, 2, 4, …, 64` s-units (the integer carry's error is a few s-units
       at the admitted extents) along **one direction** `u` (finding r21-5): the normalised sum of the feasible-side
       unit normals, in the walker frame, of everything `F` refuses at `p_W`'s nearest rounding — a contact's `n̂_j`, a
       limit face's `∓ê_k` — under the grounded law projected into the support plane, `u ← u − (u · n̂_S) n̂_S` renormalised — or, when that sum is shorter than 10⁻³ (opposing
       failures), the most violated one's alone (ties as in step 2) — each with its eight roundings, in that order; the
       first that passes `F` is the response.
    5. None, or the candidate list empty, or not converged within 32 rounds (counted in `walk_blocked`): the response
       is `x′ = 0`, which `F` always accepts — every constraint is frozen. There is no pinch in Phase A.
    So the stage that ranks and the stage that stops are one test. Review r20's fractional projection — walls
    `x + y ≥ 0`, `y ≥ 0` (static, zero allowance), `d = (−100, −101, 3,600,000,000)` s-units — proposes `(0.5, −0.5, Z)`
    once the diagonal wall is in `W`; its roundings ranked by distance to `d` put `(0, −1, Z)` first, which `F` refuses
    on the diagonal, then `(0, 0, Z)` (tied with `(1, −1, Z)` and ahead of it by the floor-first rule), which `F` accepts:
    the metre along Z travels, the `y` wall never joins `W`, no fallback. Review r18's walls `x ≥ 0`, `y ≥ 0` and
    `d = (−3,600,000, −12, 3.6 · 10⁹)` s-units: the `x` wall joins, `(0, −12, Z)`'s rounding fails `y ≥ 0`, which is not
    in `W` and joins; with both in `W` the proposal is still `(0, −12, Z)` — it satisfies `y ≥ 0` within `E` (12 s-units
    against `E`'s 36) and lies nearer `d` — and its only rounding fails `y ≥ 0` again, now in `W`, so step 3 takes the
    next candidate, `(0, 0, Z)` from `A = {x, y}`, which `F` accepts: no fallback (finding r21-2). Review r19's rotated
    wall: `F` refuses `d` itself on the wall and the wall joins; `d`, which satisfies the wall continuously, stays the
    proposal and fails again (a carry artefact); step 3 takes the projection onto the wall, about `(3.009, 1.987)` in X
    and Y, whose roundings ranked by distance to `d` give `d` itself (refused), `(3, 1, Z)` (carried `(2, −2)`,
    refused) and then `(4, 2, Z)` — carried `(4, −2)`, zero normal progress — keeping the metre along Z. **Work, per
    solve** (findings r21-5, r26-4's re-derivation): the opposing-pair allowances are classified once per frozen
    contact set and shared by its displacement and velocity solves — each contact compares only the distinct
    normals (bitwise) in the 27 cells around its negation whose nearest face is nearer than itself, stopping at the
    first partner, so opposed walls of equal normals cost one comparison a contact (512 along `+X` and 512 along `−X`: at most 1,024, not 524,288; Astra r5 of
    PR #107, finding 5); `W` holds at most four members, so each enumeration has at most 15
    sets of up to three and 15 candidates, each checked against `W` (at most 60 checks); one `F` evaluation is `c_F`
    checks — `m` for the displacement (`m` contacts), `m + 3` for the velocity (and three axes' limits), **plus one
    under the grounded law** for the support-plane face. With 32 rounds of at most eight evaluations, step 3's at most
    112 (14 candidates × 8, once) and the fallback's 56 (once), a solve costs at most **`424 c_F + 1,920`** checks —
    for `m` = 1,024 (finding r17-6's dense fan) 436,096 for the displacement and 437,368 for the velocity, airborne, and
    436,520 and 437,792 grounded. **Per tick**: Phase A's four iterations of two solves, **at most 8 solves**; the
    transport, the step-up's legs and the probe are sweeps. Round 25's `8 + 12 K` solves and `512 c_F + 4,160` per
    solve are retired with the pushes, clamps and the budget ball. No plane merging is needed: `W` grows only by
    constraints `F` finds violated.
  A block at the start leaves the pose unchanged, so the next iteration recomputes the same normals from the same
  inputs and accepts `x'`, bit for bit; after a swept hit the backed-off pose is at least `r` from that triangle
  (clauses 3–4 and the backoff), where the allowance is at least 0.25 mm, and should the next start's own normal still
  judge the remainder inward, that sweep blocks at `t = 0` and this problem is solved on its normals. A response never
  repeats without progress. Review r12's corridor (a 360.4 mm capsule centred between walls 720 mm apart, both in the
  lower band) travels its whole metre.

**The clearance guaranteed** (finding r3-12): after a move that ended at a hit with `t' > 0`, the capsule's distance to
that triangle is at least `r + 1 mm · min(1, |d̂_rel · n̂| ÷ 10⁻³) − 2δ_h`; and after every tick no triangle outside the
overlap set is closer than `r − 0.5 mm` (the touching allowance keeps moves at or above `min(δ, r − 0.25 mm)`, and the
commit check refuses anything else), the overlap set including the carriage triangles of a counted pinch (finding
r10-1), against the collisions the walker's stage 5 used (an endpoint that activates later is counted, finding r11-3). Grazing travel (`|d̂ · n̂| < 10⁻³`) keeps less than 1 mm normal clearance but never penetrates.
Every position the motor commits is the end of a clear sweep that passed the commit check.

**The oracle** (findings r5-4, r8-8): an independent implementation in exact rational arithmetic (`num-bigint`
rationals in the test crate), checking the **contract**, not bit-equality.
- **Start classification first**, exactly as the cast defines it: the exact segment–triangle distance `δ*` at the
  start (exact minimisation over the segment parameter and the barycentric coordinates); penetrated below
  `r − 0.5 mm`, touching up to `r + 2δ_h`, with the inward test `−d · n* > max(0, δ* − (r − 0.25 mm))` on the exact
  closest-point direction (`d` the member's relative displacement). The cast's class and blocking must equal the oracle's unless `δ*` lies within `E` of a class
  boundary or the inward displacement within `E` of the allowance (then either is accepted).
- **Swept triangles by exact minimisation.** The squared distance between the moving segment and the triangle — over
  `t ∈ [0, 1]`, the segment parameter `s ∈ [−1, 1]` and the barycentric coordinates — is a convex quadratic over a
  polytope; the oracle enumerates the polytope's faces, solves each face's linear system exactly and takes the least
  value `D_min`; `D` at a reported time is evaluated exactly, and clause 4 by exact minimisation over `[0, t]`. It shares
  no code with `capsule_cast` (no Minkowski features, no closest approach on lines).
- **Agreement**: the contract's four clauses; normals within 10⁻³ of the exact closest-point direction at `t`.
- **Cases**: 10⁵ random (arbitrary unit axes, within the admitted extents), and **required hits and misses** at the
  contract's edges: a hit exactly at `r` (a tangent at `t = 1/3`; a face-grazing interval, the entry at its edge; review
  r7's endpoint touch at exactly `t = 1`; review r7's finite-cylinder tangent at `x = −1/3` s-unit; a face-interior touch
  `2 · 10⁻⁸` mm inside an edge, review r8's shape at admitted coordinates; review r9's near-tangent cylinder at
  `(100.0008, −75.0006)`, whose root formula is off by 3.5 · 10⁻⁵ mm along the ray; **review r10's finite edge
  without a line bracket** — triangle `(0, 0, 0)`, `(510, 0, 0)`, `(0, 100, 0)` mm, a standing capsule (`r` 360 mm)
  whose lower axis end moves from `(0, −385, 0)` by `(1000, 50, 0)` mm and reaches the 510 mm edge at `t = 0.5`, while
  the edge's infinite-line approach clamps to `t = 1`, 593.57 mm from the triangle: bracketed from the edge's valid
  interval, `t ≤ 0.51`, finding r10-2; and the same with the valid-interval step disabled, bracketed from the whole
  minimiser) — each **must hit** with clauses 3 and 4; the same paths moved out by `3δ_h` — each **must miss** — except
  review r10's finite edge, which penetrates (359.5 mm from the vertex at `t = 0.51`), so moving it out by `3δ_h` still
  hits; its **forbidden-hit companion** (finding r11-7) is the same triangle and start moving by `(1000, 25, 0)` mm, whose
  edge line still comes within `r` at `t = 1` while the finite triangle stays beyond it: the oracle's exact minimum,
  about 372.13 mm near `t = 0.5193` (asserted `> r + 2δ_h`, computed independently), **must miss**; **a
  thin triangle crossed straight through** (clause 4: the entry side is reported); **a wall-interior hit**; starts in
  each class — touching inward beyond and within the allowance, outward and parallel, penetrated, review r8's sphere
  `2.88 · 10⁻⁹` mm outside a vertex moving away (touching, not blocked) and its time reversal (blocked at 0), **review
  r9's tangent wall with 0.6 mm inward over 1,000 mm and repeated 0.2 mm inward steps**, **review r10's start at
  `δ = r − 0.4 mm`: tangential travel admitted in full, 0.1 mm outward steps admitted, a 0.01 mm inward step blocked**
  (finding r10-7); **a carriage triangle approaching a stationary capsule** (its relative displacement swept, the hit
  time and normal against the oracle's relative sweep, finding r10-1); a tilted axis whose normalised and unnormalised ends differ (one
  definition, §4.5); motion parallel to a face, an edge and an axis; `û` parallel to the face and to each edge;
  zero-area triangles; every N6 capsule query of the contact gate; **the probe sphere at the least admitted radius**
  (finding r21-8): `r` = 62.5 mm, `h` = 0, swept down −Z onto a triangle's face interior, along a path tangent to an
  edge's finite cylinder and to a vertex's sphere, each at exactly `r` (**must hit**, clauses 3 and 4) and moved out by
  `3δ_h` (**must miss**), against the oracle's exact point–triangle minimisation, with the reduced feature set's
  nominating feature asserted (face, edge, vertex) and the start classes at that radius (touching, penetrated,
  touching moving away). Run on both targets, whose outcomes are also bit-equal to each other (the no-FMA contract).

### 4.6 Ground, steps and slopes

**Walkable triangles.** A triangle is walkable for an actor when its face normal, oriented to the walker frame's +Z,
makes at most the actor's `maxClimbAngle` (the stored value, never a constant) with +Z: `n̂ · ẑ ≥ cos(maxClimbAngle)`
in binary64 (F8-2), under the tolerance contract of §4.5: a triangle within 10⁻⁹ rad of the admitted angle (20°–70°,
§3.4) may be judged either way, and no test pins that boundary (the exact `I512` comparison of rounds 6–7 is removed).
**No per-actor table is stored** (finding r13-9): walkability is decided at query time from the triangle's own unit
normal — which the narrow phase computes from the triangle's vertices anyway — against the walker frame's +Z carried
into the member (the section's own +Z when unrotated) and the actor's `cos(maxClimbAngle)`, one comparison.
**The carried up direction `ẑ_m`** (finding r33-2) is **not** the capsule's ppm axis. That axis (§4.5) rounds each
component to 10⁻⁶, which moves a direction by up to about 10⁻⁶ rad, three orders beyond this test's 10⁻⁹ rad band.
`ẑ_m` is computed at full binary64 precision from the **canonical rotations** of the links between the walker's frame
and the member's frame (F4's `i32` quaternions at 2³⁰, the start or end pose the test names). Each quaternion is
divided by the `libm` square root of its sum of squares, as F4 row 8 normalises; each link's rotation matrix is formed
from it by the standard quaternion-to-matrix formula and applied to the vector in turn (inverse links by the transpose),
with no FMA and no rounding to ppm, `i32` or the lattice in between; and the result is divided by its own length. A
carriage adds no rotation. The comparison is `n̂ · ẑ_m ≥ cos(maxClimbAngle)`, the cosine taken once by `libm::cos` of
the stored µdeg converted to radians in binary64. **The same `ẑ_m` and the same comparison decide walkability
everywhere it is decided**: the ground step's candidates (selection, step 2 below), the support's revalidation (§4.3
step 0, at the support's end pose), the support re-probe after a stance change, and restore's walkable-support check
(§2.4, at `K`'s poses). The airborne crossing test's facing-up comparisons (`n̂ · ẑ > 10⁻³`, step 2) use it too. The
ppm axis `û` stays the capsule's in casts, clearance and occupancy, where §4.5's distance contract bounds its effect.
Review r33's case: a ship rolled by the canonical quaternion `[453782946, 0, 0, 973140557]` (`x, y, z, w`), its
ship-local horizontal deck seen from the hangar frame, makes about 50.000005° with `ẑ_m`, 8.7 · 10⁻⁸ rad beyond the
Player's 50°. That is far outside the 10⁻⁹ rad band, so the deck is **refused** on both targets. The ppm axis
`(0, 766044, 642788)` would have made it 49.999967° and admitted it. So the
session's memory does not grow with the number of actor sections (round 12's table would have taken one bit per
triangle per actor: 2 GiB for 1,024 actors on a `2²⁴`-triangle environment), and the forest bound `20 N + 32 T` is
the whole per-triangle cost. `minFallAngle` and `minSlideAngle` are carried and unused
(Declared).

**The ground step** (step 4 of §4.3; findings r3-12, r4-2, r5-3, r5-8, r7-5, r8-3, r8-4), with `f₁` the feet after
collide and slide — **the end of a clear sweep** — and `f_s` the **reference start**: under the grounded law the
transported starting feet `f₀'` at the **reference height** `ref` (`f₀` carried with its valid support over the tick,
its height `min(f₀'_z, z_s)`, §4.3 step 0), under the airborne law `f₀`. The step limit measures only the climb **beyond** what the support itself did.
1. **Probe: one multi-hit query over the intended interval.** A sphere of radius `r_g = min(spread) ÷ 2` (125 mm for
   Stand, Declared reading; at least 62.5 mm by admission) sweeps straight down the frame's −Z at `f₁`'s horizontal
   position, its lowest point from `top = max(f_s_z, f₁_z) + g + 1 mm` down to `bottom = f₁_z − g` under the grounded
   law (stairs down), or to `bottom = f₁_z` under the airborne law (the tick's fall is already between `f₀_z` and
   `f₁_z`). Its span is `top − bottom ≤ 2g + 1 mm + |f₁_z − f_s_z|` (F8-11). **The upper endpoint** (finding r6-10):
   the extra millimetre puts a tread exactly at the step limit below the start, so it is met at `t > 0`. **Contacts at
   the start are kept, not skipped** (finding r12-2): a triangle within `r_g + 2δ_h` of the start sphere — touching or
   penetrating it — is a contact at `t = 0` with `c` its point closest to the start sphere's centre, and goes through
   step 2's per-triangle tests like any other. Under the grounded law such a contact has `c_z` near or above the start,
   so the step limit refuses it unless it is a real step within `g`; under the airborne law the crossing test decides.
   Round 11 discarded them, which is sound for static geometry but not for a **moving slope**: a walkable deck moving
   along its own plane rises at a fixed horizontal point by `(T · n̂) ÷ n̂_z` — review r12's 45° deck `z = x` translated
   by `(−160, 0, +160)` mm, each component within `V_sup`, rises **320 mm** under a stationary airborne crouched walker
   at the origin, so the probe sphere starts 110.31 mm from the plane, inside its 125 mm radius; the feet crossed the
   plane (`h₀ = 0`, `h₁ = −320` mm) and the crossing now finds it at `t = 0`: `z* = z_p`, the feet adjusted up 320 mm
   along +Z (the deck, penetrating the body after the quasi-static move, is in the adjustment's overlap set), grounded on
   the deck with its two skins of clearance. **No walkable plane the
   step limit accepts starts inside the probe** (finding r9-8): admission requires, for every stance, `r_g · sin θ ·
   tan θ ≤ g ÷ 2` at `θ = maxClimbAngle` (§3.4: the contact point on a slope of the maximum angle lies `r_g sin θ tan θ`
   above the plane at the feet, so a walker standing on such a slope is within half its step limit — the Player's Stand
   114 mm ≤ 295 mm, Crouch 114 mm ≤ 175 mm). A plane the step limit accepts at `f₁`'s horizontal position rises at most
   `g − r_g sin θ tan θ` above `f_s` there, so the start sphere's centre, `g + 1 mm + r_g` above `f_s`, is at least
   `(1 mm + r_g (1 ÷ cos θ − cos θ) + r_g) cos θ ≥ r_g + cos θ · 1 mm` from it along its normal: never penetrated. Review
   r9's crouched capsule with 1,000 mm spreads on a 60° maximum (`500 · sin 60° · tan 60° = 750 mm > 175 mm`) is refused at
   admission. **A moving support is
   always inside the span** (finding r8-4, by admission): a support moves at most `V_sup ÷ 60` = 166.7 mm in a tick per
   axis (§3.4), below half the smallest admitted leg gap (175 mm), so a deck that crossed the feet during the tick ends
   between `f₁_z` and `f₀_z + τ + 166.7 mm < top`, and the per-triangle crossing test below sees it — for a level deck; a **sloped** deck moving along its own plane can
   rise farther at the feet (`(T · n̂) ÷ n̂_z`, review r12's 320 mm) and is then seen as a start contact (above). **The probe finds every crossed plane that ends at most
   `g + r_g` above the feet** (finding r12-2): such a plane meets the probe's vertical at or below the start sphere's
   centre (`max(f_s_z, f₁_z) + g + 1 mm + r_g`), so it either reaches into the start sphere (a start contact) or lies
   wholly below it (a swept contact); a crossed plane ending higher — the feet more than a leg gap and a probe radius
   under it, as a 70° deck moved 236 mm horizontally in a tick (166.7 mm on each of two axes; it rises 648 mm at the feet) would leave a crouched walker — **is not a support** (Declared: the
   walker is under or inside it, not on it), and the airborne crossing test refuses `−h₁ > g + r_g` explicitly, so the
   query and the test agree; review r8's 1 m
   rise in one tick (60 m/s) is outside admission. The query returns **every** eligible triangle's own earliest contact
   in the span (§4.5's narrow phase per triangle, a carriage's triangles at the carriage's end offset) and its **contact
   point** `c`, the point of the triangle closest to the sphere's centre at that `t`. (`c` and the triangle's plane are computed
   in the member's frame and carried into the walker's frame with the member's **end** pose, the one pose the step test,
   `z*`, the adjustment and the commit check all use; round 19's sweep.) **Grouping is defined by an anchor,
   never by adjacent matches** (finding r12-8): the contacts are **stably sorted** by `(t, member, object, endpoint,
   triangle)` — `t` as its binary64 value, the key breaking ties, so the order is the same whatever the BVH's traversal
   order — and taken in that order; a contact starts a new group, as its **anchor**, unless it lies within 10⁻⁶ in `t`
   **and** 1 µm in `c` of the **current group's anchor** (not of the previous contact), in which case it joins that
   group. So three flat supports 0.75 µm apart (contact times about `6.35 · 10⁻⁷` apart on the standing probe's
   1,181 mm span) form `{first, second}` and `{third}` in every traversal order and under every permutation of their
   ordinals' assignment to positions. Groups are ordered by their anchors.
2. **Candidates, decided per triangle** (finding r7-9). A triangle of a group **passes** when it is walkable, **its
   transport of the feet it would commit — `f₁`'s horizontal position at that triangle's own `z*` (step 3) — is within
   `V_sup`** (at most 600,000,000 s-units on every axis; finding r31-4: checked here, during selection, so a deck too fast
   to support the walker never masks a valid one — the group, and then the later groups, fall through to the next
   passing triangle), and:
   - **grounded law — the step limit on the actual contact, beyond the walker's own slope** (findings r4-2, r7-5,
     r12-1, r13-3; §4.3's grounded tick): a triangle coplanar with the support `S` passes; any other passes when
     `c_z − z_S(c) ≤ g_s = g + 0.25 mm` (Stand 590.25 mm, Crouch 350.25 mm; finding r15-2), `z_S(c)` the height of `S` at the end pose at the point of its
     horizontal footprint nearest `c_xy` — so a 591 mm tread is refused at its edge as on its face, from any approach
     offset, a deck that carried the rider up is not a step, and the walker's own slope is never one;
   - **airborne law — crossed by the feet, relative to that triangle's support** (findings r5-3, r6-4, r7-8): `h₀` is
     the height of `f₀` above the triangle's plane **at its support's pose at the tick's start** (the member's link and
     carriage offset after stage 1, before any stage-3–5 motion) and `h₁` the height of `f₁` above the plane **at its
     pose at the tick's end**, each along the walker frame's +Z, `f₀` and `f₁` carried into the member's frame by the
     respective link (F8-7). It passes when the plane faces up at both poses (`n̂ · ẑ₀ > 10⁻³` and `n̂ · ẑ₁ > 10⁻³`: a
     deck vertical or reversed at the tick's start does not pass that tick, and `h₀` never divides by a small number;
     Declared), `h₀ ≥ −τ`, `−(g + r_g) ≤ h₁ ≤ 0` (the lower bound is what the probe can see, finding r12-2) and `h₁ ≤ h₀ + E`, `τ = 1 mm` (Declared: it covers the feet's rounding at a
     relocation and F8-11; the relocation error is micrometres, WP-F3 §6), in binary64 with `E ≪ τ` (§4.5). So a rider
     that crosses into the hangar frame off a platform rising at 2 m/s, moving up 30.6 mm while the platform rises
     33.3 mm, lands on the next tick (`h₀ ≈ 0`, `h₁ = −2.725 mm`); for a static support both poses coincide. An airborne
     walker lands only on a surface its feet passed this tick — after a jump, a fall or a relocation — never on one up
     to a leg gap above them. **After a relocation of a grounded walker** (`reacquire` set, §5.2; finding r14-5) a
     triangle also passes by the grounded step test against the committed feet — its finite contact within the
     grounded probe's span (down to `f₁_z − g`) and `c_z − f₀_z ≤ g_s` — once, on that tick.
   The group is a **candidate** when any of its triangles passes; the recorded support is the **passing** triangle
   least by `(member, object, endpoint, triangle)`, and **that triangle supplies everything taken from the group** —
   its own contact point's `c_z` and its own plane for `z_p` (step 3), never the anchor's (finding r12-8) — so of two supports that coincide at the tick's end the one the feet
   crossed is taken, whatever their ordinals. The contact is the **first candidate** in group order. **Groups that are
   not candidates — non-walkable, too high, not crossed — are passed over and never end the search**, so refusing a
   higher contact never discards a valid lower support (finding r5-3). A lower candidate found through a passed-over
   surface is still reached only if the capsule's own vertical adjustment (step 4) is clear.
3. **Support height at the committed feet** (finding r5-8). The target height of the feet is
   `z* = max(bottom, min(c_z, z_p))` (F8-11), `z_p` the support triangle's plane height at `f₁`'s horizontal position
   along +Z. On a planar walkable face the probe touches uphill of the feet, so `z_p ≤ c_z` and the feet go onto the
   plane, not to the contact point (on a 45° plane `c_z − z_p = r_g sin θ tan θ` = 88.4 mm); at an edge, `min` keeps
   the feet at or below the contact; `max` keeps them in the probed span. The feet's own climb above the support's surface,
   `z* − z_S(c) ≤ c_z − z_S(c)`, is within the step limit too. **The body capsule clears the support plane** (finding r10-3): with the feet on a
   walkable plane, its lower sphere's centre is `(g + r) cos θ ≥ r + 2 mm` from it by §3.4's stance clearance rule, so
   the vertical adjustment onto the plane is never obstructed by the support itself, and the commit check never sees it
   as touching or penetrated.
4. **Vertical adjustment and commit** (finding r8-3: **every committed position is the end of a clear sweep**). The
   capsule sweeps from `f₁` toward `(f₁_xy, z*)` along ±Z (§4.5's cast **against Phase A's geometry** — static geometry at its end pose, the support's own carriage at its end offset (finding r9-5), **every other carriage as its whole swept volume for the tick** (finding r27-3: the adjustment is a move like any other, so it never enters space a carriage occupies at any time in the tick) — and then §4.5's commit check):
   - **Recording a support, on every path** (finding r29-k2): a support is recorded — here, at a promoted obstruction
     below, at a step-up's settle, at a reacquisition after a relocation, at a stance re-probe — **only if its transport
     of the committed feet is within `V_sup`** (at most 600,000,000 s-units on every axis, the limit revalidation and
     restore use); otherwise `grounded ← 0` with no support, the walker airborne from the next tick (the feet stay where
     the adjustment left them). So no tick ends grounded with a `support_vel` restore would refuse.
   - **unobstructed**: the feet reach `z*`; `grounded ← 1`, the support recorded with its transport of the committed
     feet (§4.3 step 4) when that transport is within `V_sup` (above), `vel` ← the tangent velocity on that support (§4.3 step 4: the horizontal relative velocity
     with its `ρ`, plus `support_vel`; finding r13-2);
   - **obstructed going down**: the feet stop where the cast stopped (backed off by the skin). **The obstruction becomes
     the support only if it is a physical triangle at its end pose and passes step 2's own test** — the earliest hit
     sets where the feet stop, and the support is chosen **at the reported hit pose** (finding r30-3), before the skin's
     backoff: from **every eligible physical triangle within `r + 2δ_h` of the capsule at the reported time** (so a face
     tied with the stopping one is considered whatever its ordinal), the least by canonical key; the **backed-off feet**
     are what is committed, and the support's transport is taken at them (round 29 searched at the backed-off pose, where
     a plate met at a 200 mm horizontal offset lies about 361.001 mm from the axis, beyond the 360.002 mm threshold) (finding r29-3: a plate translating along its own
     edge stops the descent with its start cap and its end cap at once, and the start cap's ordinal 0 no longer hides the
     physical end cap) (findings r12-1, r28-2): static geometry, the support's own carriage, or the **end cap** (face `1`) of another
     carriage's prism checked against the end pose; a transient prism face (a start cap or a side) can stop the
     adjustment and leave the walker **held** above the probe's candidate (below), but it is never recorded — the support
     encoding names only authored triangles at their end poses. The test is walkable and, under the grounded law, its
     contact within the step limit as step 2 measures it (coplanar with the support, or `c_z − z_S(c) ≤ g_s`),
     under the airborne law crossed — with `c` the cast's contact point
     on it. Round 11 promoted any walkable obstruction: review r12's Player 50 mm short of a 591 mm tread, moving 93 mm
     at RunFast, catches the tread edge with its body; the probe rightly refuses the tread's top and selects the floor,
     the adjustment down then stops on that same top 2 mm above the floor, and recording it let the next tick's 590 mm
     allowance admit the tread. Now: an obstruction that passes is the support at the committed feet; one that does
     not leaves the walker **held** — `grounded ← 1` with the probe's candidate (the floor) as its support, the feet
     where the cast stopped, above that support, counted (`walk_blocked`) — and because the step limit is measured from the
     support's surface under the contact, `z_S(c)` (the floor), the held feet never raise its base: the tread stays
     591 mm above it and is refused at every tick. With riser blocking (§4.3's grounded tick, finding r13-1) a walker no
     longer reaches this state by riding up an edge; it remains for an obstruction met going down;
   - **obstructed going up** (a ceiling or overhang above the step, or a carriage carrying the rider toward a
     ceiling): **blocked at `f₁`** — the feet stay at `f₁`, which the clear sweep of collide and slide reached,
     `grounded ← 1` with the candidate as the support (the capsule cannot rise onto it, so the walker stands below it,
     its legs in the leg gap), its horizontal velocity relative to the support kept, counted (`walk_blocked`). No
     rollback runs: the round-4 rollback to `f₀'` is removed, because `f₀'` (where the support carried the feet) need
     not be clear — review r8's carriage raising a rider 100 mm under a ceiling 40 mm above its head would put the
     capsule 60 mm into the ceiling there. Next tick the grounded law finds the same support within the step limit and
     stays blocked until the obstruction clears; a walker blocked under a low ceiling walks on with its feet below the
     step and rises onto it where the ceiling allows (Declared).
5. **No candidate**: `grounded ← 0`, support cleared; the walker falls from the next tick.

So a support is recorded only with the feet at a clear committed position, at or below the support's height there,
or held above it by an obstruction the step test refused (which never raises the next tick's reference, finding r12-1).
The walker steps up onto a walkable top within the leg gap when its capsule fits above it, and steps down within it. A
narrow ledge supports the walker when the probe sphere finds it (a 0.25 m foot, Declared); a tread that neither of two
successive ticks' probes selects is not stood on, and the walker passes over it at its support's height (§4.3,
findings r21-7, r22-4, Declared). On a walkable slope the
horizontal move and the probe keep the feet on the plane (the data's `groundSlopeSpeedScale` is 0); a non-walkable
surface supports nothing, and an airborne walker beside it falls unless a candidate lies within the probed span below,
which its capsule's vertical adjustment must reach unobstructed.

**Support transport** (finding r7-10), always in the walker's frame and taken at the feet. A support has a **pose at
the tick's start** — its member's links after stage 1 and, for a carriage triangle, the carriage's offset before
stage 4's settling (§6.3) — and a **pose at the tick's end** — the links after stages 3–5 and the offset after
settling. The transport of a point `p` is computed from **one support-local point** (finding r17-7): `s` = `p` carried into
the member's frame by **the inverse of one named pose**, then `s` carried out with the end pose **minus `s` carried out
with the start pose** (F8-7 each way; both forward carries use the same rounding, so equal poses give exactly zero).
**Which inverse, for each use** (finding r18-7): the **starting feet** `f₀` (revalidation's `v_sup`, §4.3 step 0) use
the **start** pose's inverse, since `f₀` is where the feet were on the deck at the tick's start; the **committed feet**
(the stored `support_vel`, §4.3 step 4, and the ground step's records) use the **end** pose's inverse, since they are
where the feet are on the deck at the tick's end. On a rotating deck the two select different deck points — the brief's
10 m, 30°/s fixture differs by about 0.762 mm a tick between them — so each use is fixed. Round 16's `p` into
the member and back, minus `p`, moved a still rider: for a parked ship at yaw 60° (rotation entries `536870912` and
`929887697` at `2³⁰`), the foot point `(10000, 0)` mm came back 18 s-units off in X, every tick. The transport is: the displacement of the deck point under `p`, rotation included, not the
instantaneous `v_s + R v + Ω × R r`. For member 1 of a content frame it is zero; for member 1 of a ship frame, the
carriage's displacement along its axis (zero off the carriage); for a ship seen from its parent (members 2 and 3), the
ship's translation and rotation over the tick. **A support moving faster than `V_sup` = 10 m/s** (a transport beyond **600,000,000 s-units**, exactly 10 m/s over one tick,
on any axis; compared in integer s-units, never through micrometres, so 10 m/s plus one µm/s — 600,000,060 s-units — is refused; finding r11-6; §3.4) **is not a support** (Declared Phase 1 limit: walkers ride lifts and parked or
creeping ships, not ships in flight): revalidation fails and the airborne law runs. A rider that relocates to the
hangar at the ground stop carries its velocity (F4's point velocity at the relocation, §5.2) through the relocation;
the next probe in the hangar frame derives the new support's transport. A carry the link refuses refuses the move
(§4.4).

### 4.7 Stances

The live input's crouch flag selects Crouch while held. **Either change** happens only when the new stance's capsule at
the current feet — the tick's committed feet, against geometry fixed at the tick's end, carriages at their end offset,
as everything after collide and slide (§4.5; round 10's sweep: no carriage motion is applied to it a second time or
left out) — touches no triangle of the contact set less the overlap set (a zero-length cast after locality, every computed distance `> r`,
under §4.5's contract: within `E` of `r` either way); otherwise the stance stays and is retried next tick. `StandSquashed` is not
modelled. **When a change takes effect** (finding r29-4): it is decided at stage 5 after the tick's ground step, from
that tick's live input, and takes effect at once — the walker's `stance` is the new one from that point of the tick —
and, **whenever the walker is grounded after that ground step** — whichever law ran, a tick that began airborne and
landed included (finding r30-5) — **the support is re-probed with the new stance** before anything is published: the new
stance's probe (its own `r_g`, from the committed feet, §4.6 steps 1–3, no vertical adjustment) must find the recorded
support among its passing candidates; otherwise `grounded ← 0` and the support is cleared (the next tick's airborne law
and ground step take over; a support at the feet is found again there). So `grounded` and the support are always the new stance's, a checkpoint taken on the tick of the change
holds them, and a jump on the next tick departs only from a support the new stance's probe reaches: an actor with a
125 mm standing and a 62.5 mm crouching probe, feet 100 mm beyond a flat ledge, crouches, loses the ledge and falls,
where round 28 kept it grounded and let a fresh jump take off from the ledge it no longer reached.

### 4.8 Zero and tilted gravity

- `g_z ≥ 0` (zero gravity, or none pulling toward −Z): the airborne law (§4.3 step 0), no probe, no jump;
  `grounded ← 0`; collide and slide act.
- `g` not along −Z with `g_z < 0`: the capsule stays upright in the frame; the probe runs along −Z; the grounded law
  ignores `g` (its horizontal part included), the airborne law adds all of it.
The ship frames and hangars have gravity along −Z (the hangar grids; the C2's grid; the Golem's, `DRAK_Golem`
`VehicleComponentParams.physicsGrid` (0, 0, −9.81) m/s², not inheriting, in the LIVE 4.10.2 record; PR 1's archive
test prints and checks it). **Green Glade's exterior frame has none** (finding r10-4; WP-F3's gravity register: the exterior has no
grid, L1 inherits a zero vector, its ancestors supply none): a walker that leaves the Golem's grid at its start pad is
relocated into a zero-gravity frame and floats there — the route's one zero-gravity case. Both cases are Declared and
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
source is that grid with that vector, in the ship's frame, over the whole frame **for an entity the crossing rules keep
in it** (a walker is normally in the frame only while inside or within its exit band, §5.2). Otherwise the walk
continues to the parent.

**Gravity follows geometric containment, not retained membership** (finding r11-8, Declared). An exit can be refused
and the walker kept in the ship frame beyond the band: the carried velocity beyond ±100 m/s (stepping off a carrier
at 101 m/s), a destination capsule that fails the commit check (§5.2), a refused link. For a walker in a ship frame `S`
whose stage-2 snapshot meets **the exit condition** (`not inside(S)` and `dist(S) > r`, §5.2's predicates, on its
capsule axis as stage 1 left it), F5's walk **skips `S`'s grid row** and continues to the parent, carried into `S`'s
frame as any parent source is: the walker feels the gravity of where it geometrically is, as it would after the
relocation, not the ship's whole-frame grid in deep space or beside a parked ship. Its membership is unchanged and the
exit is retried at every stage 6 (one crossing once the cause clears). Consequence: a walker stepping off a ship moving
faster than 100 m/s relative to its parent stays a member of the ship's frame indefinitely, under the parent's gravity
(zero in deep space), drifting away in ship coordinates until the faces of its ±2²² mm bound stop its moves; Phase 1 has no route case of
walking off a ship in flight. The client's grid rule (Sourced)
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
  **Reacquisition** (finding r14-5). The crossing test measures the feet against a triangle's **plane**, which is right
  for a walker that was falling but not for one that was standing at a **finite edge**: review r14's walker with its
  feet 50 mm beyond the upper edge of a 45° ramp `z = x` that ends at `x = 0` is supported at the edge (committed
  height `min(c_z, z_p) = min(0, 50) = 0`), and after a level ship-to-hangar relocation the plane extended under its
  feet is 50 mm above them (`h₀ = −50` mm), so the crossing test refuses the deck still under its foot, for good. So a
  relocation of a **grounded** walker (a ship crossing or F5's body crossing; not `Place`) sets the walker's
  `reacquire` flag (§2.2), and on the next tick's ground step a candidate passes **either** the crossing test **or the
  grounded step test against the committed feet**: walkable, its **finite** contact within the grounded probe's span —
  the probe from `max(f₀_z, f₁_z) + g + 1 mm` down to `f₁_z − g` — with `c_z − f₀_z ≤ g_s` (`f₀` the feet the relocation
  carried; there is no support, so no coplanar exception), exactly what the walker would have accepted had it stayed
  grounded. **Its lifetime** (finding r15-7): it is set by an automatic relocation when the walker was grounded **at the
  start of that stage 6**, so a sequence of automatic relocations in one stage 6 — an F5 body crossing followed by a
  ship entry — keeps it (the first one clears `grounded`, which round 14 then read as "airborne" and cleared the flag
  before the finite-edge probe ran); it is **consumed by the walker's next motor tick** (stage 5), by that tick's ground
  step when one runs and otherwise at the end of the walker's stage 5 — in zero gravity, on a jump — so a walker that
  exits into zero gravity and floats for minutes cannot later use a grounded step allowance; `Place` clears it. So it
  reacquires at most once, on the tick right after the crossing, and never turns a fall into a landing: **an airborne walker
  approaching the same edge from below**, never grounded before its relocation, still needs the crossing and still
  fails it.
- **Membership**: `+1`, checked; with the carried velocity beyond ±100 m/s, a position outside ±2²² mm of the new frame's origin, a
  refused link, the depth limit, an exhausted epoch, or — for **every automatic relocation**, a ship crossing or F5's body crossing of a walker, `Place` alone excepted (round 12's sweep: the body crossing changed the frame without the check the ship crossing applies) — **a destination capsule that fails
  the commit check** (finding r9-6, below), the relocation is refused and nothing changes, the epoch included (a crossing is
  retried next tick).
- A relocation increments membership once; a tick can relocate a walker several times only through F5's body
  crossings (WP-F5 §2.5, each one increment) followed by at most one ship crossing below.

**Crossings** (stage 6, at most one ship crossing per tick, after F5's body crossings). Both tests are made on **one
capsule, the ship's capsule** (finding r3-13): the capsule upright **in the ship's frame** (axis the ship's +Z) standing
on the walker's feet carried into that frame. Its **axis segment** `A` runs from `feet_S + hc − h` to `feet_S + hc + h`
along the ship's +Z. Two predicates on `A` and the ship's `Grid` (finding r5-10). **Each takes its segment as an
argument** (finding r33-3): membership, the exit and entry rules below and stage 2's gravity test pass `A`, the ship's
capsule; §4.4's `Hull` test passes the query's own axis. On a rolled ship they differ, and one result is never
reused for the other.
- **`inside(S)`** — **axis containment**: `A` meets the **closed** `Grid` volume (some point of `A` lies inside it or
  on its boundary). This is what `contact::in_grid` tests (an axis segment, no radius), decided in binary64 under §4.5's tolerance contract (within `E` of the boundary either way).
  **Its own query, not the contact sweep's** (finding r16-4): containment is global — an axis at the centre of a 20 m
  grid box meets no boundary triangle near it — so it is two queries on the `Grid` tree: (1) **boundary and distance**, local: the
  axis segment against the `Grid` triangles whose AABBs meet **the segment's AABB expanded by `r + 2E`** on every axis
  (finding r18-1), and over those candidates two separate thresholds — inside when any is within `E` of the segment
  (`in_grid`'s `separation` test), and `dist(S)`, the least distance to them, for the exit test (`> r`) — so a face
  within the exit band is always a candidate (round 17 queried the bare segment box, so a walker 180 mm outside a flat
  face, its distance inside the 360 mm band, missed the face, read `dist > r`, could exit early and lose ship gravity
  at stage 2); (2) **parity**, a **ray traversal**: from the capsule centre along +X to the `Grid`
  tree's root AABB, visiting every node the ray's AABB meets, and counting, **per grid object**, the triangles the ray
  crosses with `in_grid`'s top-left ownership of shared edges, so the axis is inside when any object's count is odd
  (two overlapping grid objects never cancel). **Parity needs closed objects** (finding r27-7): admission checks it — at
  bundle merge (`check_bundle`) and at session admission, on each `Grid` object's mesh **exactly as the parity test
  quantises it** (its integer-millimetre vertices, degenerate triangles dropped), the object is **closed** when every
  undirected edge, a pair of integer vertices, is used by an even number of its triangles (its mod-2 boundary is empty,
  which is what makes every ray's crossing parity independent of the ray); an object that is not is refused by name
  (section, object, and one unpaired edge) — a grid box missing its −X face would otherwise give an axis just outside the
  missing face one crossing, through the +X face, and admit the walker to the ship and its gravity outside the volume.
  A T-junction (a vertex on another triangle's edge) leaves edges unpaired and is refused likewise (Declared: the grid
  meshes must be edge-matched). **The parity is exact** (finding r17-1): the capsule centre is a lattice
  point and the grid vertices integer millimetres, so after locality the projected-edge signs
  `dy (p_z − a_z) − dz (p_y − a_y)` (vertices and centre in s-units relative to the rebase origin, below 2⁵⁰), the sign
  of the face normal's X component (integer, from the vertices in mm) and the forward-ray sign `(t₀ − p) · n` are
  evaluated in `i128` (products below 2¹⁰⁷), never in binary64, and the top-left rule breaks their exact zeros. Round
  16's binary64 edge tests let both triangles of a diagonal face claim one ray — review r17's box with X faces at
  ±1,000 mm and a +X face split along the YZ diagonal `(0, 0)–(2000, 2001)` mm, the centre at X = 0 and
  `1,200,001 ÷ 3,600,000` of the way along that diagonal, gave `+2.33 · 10⁻¹⁰` and `+4.66 · 10⁻¹⁰` mm², an even
  count, and "outside" 500 mm deep inside. The boundary query stays binary64 under the tolerance contract (it is
  local, and only decides within `E` of a face). The ray's **own locality bound** is its AABB, the centre to the root
  AABB's +X face, within the vehicle's ±2¹⁸ mm extent, so `e_q < 2¹⁹` mm and §4.4's rebase bound holds; the ship's
  locality test uses that box. Stage 2's gravity test (§5.1) uses the same two queries.
- **`dist(S)`** — the least distance from `A` to `S`'s `Grid` triangles.

The rules:
- **Exit.** A walker in a ship frame `S` (its ship's capsule is its own capsule) relocates to `S`'s parent when
  `not inside(S)` **and** `dist(S) > r`.
- **Entry.** Otherwise, for each ship `S` whose frame's parent is the walker's frame, in persistent-id order: after the
  locality test in the parent frame (a ship farther than its grid reach plus the capsule's extent on any axis is not
  entered, and its link is not used), the walker's feet carried down `S`'s link give `feet_S`; the walker relocates into
  `S` when `inside(S)`; the first such ship wins.
- **Destination clearance** (finding r9-6). The tested capsule is the ship's; the capsule the walker will have is
  upright in the destination frame. On a rolled ship they differ (rolled 90°, the ship-frame capsule lies on its side
  in the hangar, the hangar-frame one spans 590 to 1,610 mm above the feet), so before an automatic crossing
  commits, the walker's capsule in its stance at the carried feet in the **destination** frame is classified against
  the destination's contact set (§4.5's commit check): a triangle in the penetrated class refuses the crossing — no
  relocation, the membership epoch unchanged, the walker still in its old frame — and the crossing is retried at the
  next stage 6. When the obstruction clears (the walker moves, or the ship turns), exactly one crossing follows. The
  commit check decides each ship's `Hull` in the destination's contact set by §4.4's rule on **the destination
  capsule's own axis**, never on that ship's upright membership axis (finding r33-3). Tests:
  review r9's rolled exit under a hangar ceiling 1,100 mm above the feet, and a rolled entry under a ship-frame
  obstruction — both refused with the epoch unchanged for 60 ticks, then one crossing once cleared; and **review r33's
  rolled wall**: an exit from a level ship into the hangar beside a second ship rolled 90°, the destination feet at
  that ship's local `z = 0`, its grid box between `z = 800` and `1,400` mm, and one of its exterior hull triangles
  through the destination capsule (the second ship created there with the walker already in place). The crossing is refused, epoch unchanged, for 60 ticks, then exactly one crossing
  follows once the second ship is moved clear. It would have been made into the hull had the second ship's membership axis, which meets the box, been
  used.
- **Hysteresis** (Declared): an axis outside the grid at a distance in `(0, r]` keeps whichever membership the walker
  has; a distance within `E` of 0 or of `r` may be judged either way (§9.3), which the band of `r` makes harmless. Both tests
  read the same feet point and the same axis, so the band is `r` (360 mm standing) whatever the ship's attitude, against
  a relocation error of micrometres (WP-F3 §6). On a rolled ship the walker's own capsule in the hangar frame differs
  from the ship's capsule, but it is never the one tested.
- **Tests**: stationary feet with `A` 1 µm inside the grid, and outside it at `r/2`, `r − 1 mm` and `r + 1 mm`, from both starting
  memberships: 1 µm inside, a walker outside enters and one inside stays; at `r/2` and `r − 1 mm` neither changes; at `r + 1 mm`
  one inside exits and one outside stays; and a stationary walker at a grid face of a ship rolled 0°, 45° and 90° for
  3,600 ticks: no relocation after the first. With F5 and F6 (finding r6-9): a walker aboard a quantum-capable ship
  across its leg's arrival tick (frame and membership unchanged, walking continuous, no crossing); a walker entering a
  ship on the tick that ship arrives in the walker's frame (the post-arrival link); **beside it, a walker outside the
  arriving ship's grid whose capsule the arrived hull overlaps** (finding r23-5): clear at its stage 5, membership and
  frame unchanged by the arrival, `walk_overlaps` counted once on the arrival tick by the arrival check and again by the
  next stage 5's start classification, the walker not moved, then walking out with its distances returning above
  `r − 0.5 mm`; checkpointed on the arrival tick, restored (accepted), and the next tick's pose, membership and count
  increment equal to uninterrupted execution, on both targets; **after the walker's own crossing** (finding r24-2): a
  walker and a ship each exiting a sibling body frame into the same parent in one stage 6, the ship's hull through the
  walker's capsule outside its grid — **in both persistent-id orders** (the walker's id below the ship's, so its
  destination clearance runs first and passes; and above it, so the ship is already a member when it is checked and the
  walker's crossing is refused, epoch unchanged) — the first order counted once in `walk_overlaps` on that tick by the
  arrival check, the walker in the parent frame; each order checkpointed on that tick and restored, the next tick's
  pose, membership and count increment equal to uninterrupted execution; a walker whose own walk is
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
  floor. PR 1's archive test prints the Golem's interior (grid, seats, ladders, lifts, apertures, sensors). If the
  Golem's exit needs a traversal F8 does not model (for example a ladder outside its grid), PR 1 reports it as a
  blocker to the coordinator before PR 2 starts; if it needs a ladder inside its grid, PR 2's reachability stops at the
  ladder's foot and Part B completes it.
- **The two Golem pads have different walking outcomes** (finding r10-4), so the real-pack acceptance is split by pad,
  both on the recorded, migrated `phase1_route` bundle (§8):
  - **Green Glade's exterior pad — the seated start and the departure** (impl PR 2, note i29: the Golem has no walkable
    interior; its pilot seat's exit end lies beside and below its hull, outside its grid). The player starts **seated**
    in the Golem's pilot seat (`player_start`, `mode` seated). The departure: the Golem lifted off its pad (an unbound
    session's `UC_DEMAND` under F4's reference model; the flight itself is F11's) with the player seated. **Leaving the
    seat here is asserted, not avoided**: the exit puts the walker in the exterior frame (outside the Golem's grid),
    where F5's walk finds no gravity, so it is airborne with `g = 0` (§4.8) and drifts with the exit point's transport
    velocity (zero on the pad): support cleared, no probe, its live input ignored, its velocity kept, `grounded = 0` at
    every later tick; collide and slide still acts. This is the declared consequence of zero-gravity traversal being out
    of scope (§12, §18; EVA's follow-up, §16).
  - **The Lorville hangar — the grounded walk-out.** With the Golem placed by the test on Lorville's free pad
    (`UC_CREATE` at that placement's **resting transform**, §8's rule — the same function the contact gate uses, never the pad's pose; the flight there is F11's; finding r12-3): the path from the pilot seat's exit end to the hangar
    floor, the frame switch into the hangar frame, grounded on the floor under the hangar's grid, and the walker
    controllable there (it walks on the floor and back into the Golem, a second crossing).
  **F0's exit wording holds**: its "ship → hangar frame switch" is the Golem → Lorville hangar crossing here and the
  C2 → hangar ramp crossings in `phase1_clearance` (the route hangars have grids; `c2_hangar`'s has none, implementation note i6); Green Glade's exterior is not a hangar, and F0 asks for no switch there.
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

- **Row**, per ship incarnation and aperture, in this order: `locked u8`, `target u8` (the commanded endpoint — the
  runtime's one recorded end per door, `FragmentTargets`, which `IsDoorOpen` reads, `SCExploration.cpp:410`: for a free
  aperture the last order, link or sensor that moved it; for a lift-bound aperture its lift's command), `by_sensor u8`
  (the runtime's `bOpenedBySensor`: a sensor opened this door and its window's end will close it; finding r36-k1),
  `sensor_last u64` (the last tick a sensor bound to it was occupied, the runtime's `LastInside`), `sensor_delay u32`
  (the largest exit delay of the bound sensors occupied so far, the runtime's `ExitDelay`, which only grows),
  `since u64`, `credit u32` (the **playback** ticks of the current stroke already behind the door when it began at
  `since`; finding r34-k1, below), `ccredit u32` (the same on the **collision** clock, the relevant clips only; finding
  r35-a1), `settled u8`, `deferred u8`. Round 35's `demand` and `effective` fields are retired (finding r36-k1, below).
  The **initial row**: `target` = the pack's `initial_open`
  (absent: closed), `locked` = the pack's `initial_locked` for a free door (finding r34-k9; 0 for a lift-bound or
  non-door aperture), `by_sensor = 0`, `sensor_last = 0`, `sensor_delay = 0`, `since = 0`, `credit = ccredit = 0`, `settled = 1`
  (finding r4-10: the authored endpoint is in force from tick 0), not deferred.
- **Lift-bound apertures** — a lift's gates, landing doors and gateways (§3.2) — take their target only from their lift
  (finding r5-6): `UC_DOOR_ORDER` on one is `DENIED`, sensors bound to one are ignored, and `locked` stays 0. An
  initially open lift gate starts with its lift target open, and the lift closes it by setting the target. A gateway's
  target is set by its lift's call sources at a press, by the lift's one retry, and by `Arrived at` (§6.3).
- **Apertures that are not doors** (finding r8-9; role `gear` or `other`, §3.2) keep their initial row for the whole
  session (Declared: the landing gear is presented by its own state, F4/F7's, not by F8): `UC_DOOR_ORDER` on one is
  `DENIED`, no sensor or lift may bind one (admission), and the shaft check ignores them.
- **`UC_DOOR_ORDER`** (24, §7.3), at stage 1: `target` and `locked` set by the action (open, close, lock, unlock,
  close-and-lock, open-and-unlock). **An order whose verb names the end the aperture already targets** (finding r37-a3)
  is `APPLIED` with only its lock change (close-and-lock locks, open-and-unlock unlocks; lock and unlock as ordered),
  `target` and the stroke untouched and **no link run**: the runtime returns success before `PlayDoor` when
  `IsDoorOpen` already matches (`ExecuteDoorOrder`, `SCShipLinkDoors.cpp:414`), so a repeated open of the C2's open
  hatch neither reopens a ramp closed since nor flips a linked toggle. Otherwise an order whose verb names an end the
  door cannot play (its `playable` bit clear, §3.2) is `DENIED` and changes nothing, as the runtime's `PlayDoor` moves
  nothing then (finding r34-k4); the at-end test comes first, as the runtime's, so an order for the authored
  unplayable end a door already has is `APPLIED`.
- **Linked doors** (finding r33-5; the runtime's item-port links, `SCExploration.cpp:284`; §3.2's `door links`). An
  applied order with a verb — open or open-and-unlock (open), close or close-and-lock (close) — **that changes its own
  aperture's `target`** first sets and re-evaluates it (an order whose end the aperture already has runs no link,
  above, finding r37-a3). The links whose `source` is that aperture and whose `on` is the order's verb then run
  **depth-first, in link order**, still at stage 1 and against the walkers as stage 1 left them. A link's wanted
  endpoint is its `verb`; a toggle wants the opposite of the target's current **`target`**. A target whose
  `target` already is the wanted endpoint is left alone and its own links are not followed (the runtime's
  `IsDoorOpen` check, `SCExploration.cpp:293` and `:296`, which reads the one recorded end — since round 36 a
  sensor-opened door's `target` is open too, so round 35's reading of a separate effective end, finding r35-a5, is the
  same test). **Each target is authorised on its own** (finding r34-a2): the runtime's recursive
  `PlayDoor` re-applies the actor's access check to every linked door (`SCExploration.cpp:242`, Ship Link's rule,
  `SCShipLinkSubsystem.cpp:13`), so a link whose wanted endpoint is open and whose target is `locked` is **refused**
  unless the order's `access` word (§7.3) grants it, and a link to an end the target cannot play is skipped alike. A
  refused target keeps its row, and its own links are not followed: that branch stops, its siblings run. In PR 2
  `access` is reserved and must be 0, so every locked target refuses a linked open; Part B (B5) defines its bit 0, the
  Ship Link owner's override for a locked exterior door used from inside, which the game sets from Ship Link's
  policy and the rules apply per target with the door group PR 4's pack carries. Otherwise the target's `target` is set as an order of that verb would set it (`locked`
  unchanged) and re-evaluated at once under this section's rules, so a close is deferred while a walker is in that
  doorway. Then the target's own links for that verb follow, one level deeper. **Each aperture is set at most once per
  order**: the ordered aperture counts as set, and a link that reaches an aperture this order has already set does
  nothing and is not followed. This is Declared. With the acyclic, at most 8-deep data that admission requires, it
  differs from the runtime only where one order reaches a target by two paths with different verbs or a toggle; the
  archive test lists every target reached by two paths. So an order sets at most the vehicle's aperture count. Lock and
  unlock alone run no link, and neither does a sensor window or a lift (admission keeps sensor-bound sources and
  lift-bound apertures out of links). Links add no state: their outcome is the targets' rows. The C2's front hatch
  opened: the hatch, then the front doors and the ramp in link order, each timing its own clip from that tick; closed
  with a walker on the ramp's doorway: the hatch and the doors close and the ramp's close is deferred until the walker
  leaves.
- **Effective target**: the row's **`target`**, for every aperture (finding r36-k1). The runtime keeps one recorded end
  per door, which orders, links, the lift and sensors all write (a sensor through the same `OrderShipDoor`,
  `SCExploration.cpp:452`), so a sensor is a **writer of `target`, never a level beside it**. Round 35's derived end
  (open while an unlocked sensor window was open) made a sensor veto an explicit close — the runtime closes at once and,
  with the walker still inside, its next sensor update reopens — and made a redundant open on a sensor-opened door
  persist past the window, where the runtime's open is a no-op (`ExecuteDoorOrder` returns when `IsDoorOpen` already
  matches, `SCShipLinkDoors.cpp:414`) and the window's end still closes it; both are retired. `target` changes, and the
  row is **re-evaluated at that moment**, at stage 1 (an order, its links, or a lift call's source), at stage 4 (the
  lift sets a target, inside its arm, before its departure check reads the aperture, §6.3) and at stage 6 (a sensor
  opens or its window's end closes).
- **A change of the effective target** at tick `k`:
  - **The stroke continues from where the door is** (finding r34-k1). The runtime starts a reversed door from its current
    playhead or the nearest frame to its current pose (`SCVehicle.cpp:530`), never from the far end. So every change
    of the effective target sets `credit` from the stroke it interrupts: with `P_old` and `P_new` the playback ticks
    (§3.2) of the old and the new end, and `done = min(P_old, k − since + credit)` the old stroke's progress (`P_old` when
    `settled`), **`credit ← ⌊P_new · (P_old − done) ÷ P_old⌋`** (0 when `P_old = 0`), exact in `u64`. **`ccredit` is
    the same rule on the collision clock** (finding r35-a1): with `C_old`, `C_new` the completion ticks of the old and
    new end (`open_ticks`, `close_ticks`) and `cdone = min(C_old, k − since + ccredit)` (`C_old` when `settled`),
    `ccredit ← ⌊C_new · (C_old − cdone) ÷ C_old⌋` (0 when `C_old = 0`). The two clocks run from the same `since` and
    differ only in their scale, so a clip that moves no aperture geometry never makes the leaf look further along than
    it is: review r35's reversible 60-tick leaf beside a 90-tick non-posing clip, fully open, closed for 10 ticks and
    reopened, gets `credit = 80` and `ccredit = 50` — open collision **10 ticks after the reversal**, when the leaf is
    back, and settled at the same tick (round 34's single `credit` opened it on the reversal tick). A finished stroke
    gives 0, a full new stroke; a stroke that has not begun gives `P_new`, the door already at the new end. For a
    reversible call (a single-procedural door, or a shared clip whose two calls have opposite signs, r40-a2), whose
    reversed close plays the same clip at the same speed — one effective playback, §3.2 (r39-a2) — this is the runtime's playhead
    exactly (`P_new = P_old`, `credit = P_old − done`); for a two-clip door it is the proportional reading (Declared:
    the runtime's nearest frame by pose is not a function of ticks).
  - **to closed**: `since ← k`, `settled ← 0`, `credit` and `ccredit` as above; **only if the collision in force just before the change was open**
    (finding r8-10) is occupancy checked (finding r4-10): if any walker's capsule meets the aperture's closed triangles
    at that moment (stage 1: walkers as the commands before it in log order left them, a `Place` or create included;
    stage 4: as stage 1 left them; stage 6: at this tick's end), `deferred ← 1` and the collision stays open. **A deferred
    close holds the interrupted opening's progress, not the close's credits** (finding r37-a4): the door has not begun
    to close, so the row keeps `credit ← done` and `ccredit ← cdone` (the opening's playback and collision ticks
    already behind it, `done` and `cdone` as above; `cdone` is `open_ticks`, since only an open collision defers). A close
    that reverses an **unfinished opening** — whose collision was still closed — takes effect at once with no deferral,
    so a walker touching the closed endpoint never switches the door to open collision. The deferral is re-checked at every
    stage 6; when clear, `deferred ← 0`, `since ← k` (the closing clip starts timing only now) and the close's credits
    are formed from the held progress by the reversal rule with no elapsed ticks — `credit ← ⌊close_play_ticks ·
    (open_play_ticks − credit) ÷ open_play_ticks⌋`, `ccredit ← ⌊close_ticks · (open_ticks − ccredit) ÷ open_ticks⌋`
    (0 for a zero denominator), the values round 36 formed at the close —, and the closed
    collision applies from tick `k + 1`. No walker ever
    steps against a closed endpoint decided while it stood in the doorway;
  - **to open**: if `deferred` (a close whose collision never closed), `deferred ← 0`, `since ← k`, and the held
    opening **resumes where it was interrupted**: `credit` and `ccredit` keep the held progress, exactly (no rounding),
    and the row settles by §6.2's predicate once both strokes are done — at once (this tick's stage 6) when the opening
    had finished, as before; `open_play_ticks − credit` ticks later when its playback still owed ticks (finding
    r37-a4: round 36 set `settled ← 1` and discarded both credits, so a gateway whose opening was interrupted at tick
    65 of a 90-tick playback, its 60-tick collision already open, looked clear to the shaft check 25 ticks early). The
    collision never left open (`ccredit = open_ticks`), so no opening clip blocks a walker; otherwise `since ← k`,
    `settled ← 0`, `credit` and `ccredit` as above.
- **Collision at tick `k`** (as read by the departure check at stage 4 and by walkers at stage 5): open triangles when
  `deferred`, or when `target` is open and (`settled` or `k − since + ccredit ≥ open_ticks`); closed otherwise (the
  collision clock, finding r35-a1). The row is **moving** while it is deferred or not settled; it **settles** —
  `settled ← 1`, `credit = ccredit ← 0` — once it is not deferred and **both** remaining strokes are done (finding
  r36-a3): `k − since + credit` has reached the playback ticks of its end (`open_play_ticks` or `close_play_ticks`)
  **and** `k − since + ccredit` its completion ticks (`open_ticks` or `close_ticks`). For a stroke from rest the
  playback ticks are never below the completion ticks (§3.2), so the second condition binds only after an asymmetric
  reversal of a two-clip door, whose proportional credits can leave the collision clock behind the playback clock:
  round 35's playback-only rule then set `settled` — which forces open collision — while the leaf still owed collision
  ticks. The flags are written at the end of stage 6, after its sensor changes and deferral re-checks, so a stage-6 change with zero-duration clips
  settles in the same tick; **one predicate**, `settled`, or not deferred and both strokes at their ticks, is what
  §6.3's lift and shaft checks read at stage 4 (without writing it) and what restore's clip-age invariant negates
  (findings r34-k1, -k8, r36-a3; round 33 waited `max(open_ticks, close_ticks)` from `since` whatever the end). So an
  opening door blocks until its clip ends, and a
  closing door blocks at once unless deferred (Declared). Times compare elapsed ticks, never a sum (§6.4).
- **Occupancy**: a walker's capsule meets the closed triangles when, after locality (§4.4), some closed triangle is
  within `r` of its axis segment (binary64 under §4.5's contract; within `E` of `r` either way).
- **Sensors**, at stage 6, in the runtime's order (`UpdateDoorSensors`, `SCExploration.cpp:441–462`; finding r36-k1):
  (1) **occupancy**, per sensor in data order: a sensor is occupied when
  a walker whose contact set includes the ship (§4.4's relation), past the sensor-reach locality test, has a capsule
  whose AABB in the ship's frame meets the sensor's stored AABB (exact `i128`, per axis; the enclosing box of a rotated
  trigger, §3.2); for each occupied sensor with exit delay `d` and each free aperture it opens, in its list order:
  `sensor_last ← k`, `sensor_delay ← max(sensor_delay, d)` (the runtime's `ExitDelay` only grows); then, **only if
  `target` is closed**, the sensor orders it open: when the aperture is not `locked` (the runtime's open order is
  refused by the lock, `FSCShipDoorPolicy::Refusal`, `SCShipLinkSubsystem.cpp:17`; Part B's owner override aside) `target ← open`, re-evaluated at once
  (§6.2's change to open, so a deferred close is reopened), and `by_sensor ← 1`; a locked one stays closed and its
  `by_sensor` is unchanged. An aperture already open — by an order, a link or another sensor — is left alone and its
  `by_sensor` unchanged: the runtime orders only a door that is not open and marks only one it opened;
  (2) **expiry**, per free aperture in ordinal order (each is independent: sensor-bound apertures source no links): one
  with `by_sensor = 1`, `sensor_last < k` and `k − sensor_last > sensor_delay` is closed if its `target` is open
  (`target ← closed`, re-evaluated: §6.2's close, deferred while a walker is in its doorway; a close is never refused
  by a lock, `SCShipLinkSubsystem.cpp:17`), and then `by_sensor ← 0` whatever its `target`;
  (3) **the activation check** (§4.5, finding r11-3): every walker within `r − 0.5 mm` of a triangle newly in force for this tick is counted in `walk_overlaps`; no walker is moved and no opening is deferred.
  So a door its sensor opened closes on the first tick whose elapsed time since the last occupied tick is
  **strictly greater** than `sensor_delay` — tick `sensor_last + sensor_delay + 1` — as the runtime's `Now −
  LastInside > ExitDelay` (finding r37-k2); an explicit
  close of it takes effect at once (and, with the walker still in the box, the same tick's occupancy reopens it, as the
  runtime's next sensor update does); an explicit open of it is a no-op and the window's end still closes it; a door an
  order opened **while it carried no sensor mark** (`by_sensor = 0`) is never closed by a sensor, while an order that
  reopens a door its sensor opened earlier — a close, then an open, both before the window ends — leaves the mark, so
  the window's end closes it all the same, as the runtime's, whose `bOpenedBySensor` stays set until its expiry
  (`SCExploration.cpp:458–462`; finding r39-a5); locking a sensor-opened door leaves it open until its window ends, then
  it closes.
- **Capacity**: every aperture of every live ship has its row reserved at `Create` (§2.4).
- Content-frame apertures (hangar doors) stay at their initial state (Declared). Ships' hull contact is unchanged.
- **Restore** checks per row: the initial-row omission (§2.4); **no row at all for a `gear` or `other` aperture** (finding r9-12: their initial row holds for the whole session, so any sparse entry naming one is refused); `since ≤ K`; **the clip-age invariant only while a clip
  is timing** (finding r6-3), the negation of the settling predicate (finding r36-a3), **checked in an order that
  cannot overflow** (finding r37-a7): first the credits' bounds — in an unsettled, non-deferred row `credit` at most
  the end's playback ticks and `ccredit` at most its completion ticks; in a **deferred** row, which holds the
  interrupted opening's progress (finding r37-a4), `credit` at most `open_play_ticks` and `ccredit` exactly
  `open_ticks`; `settled = 1` ⇒ `credit = ccredit = 0`; **`credit = ccredit` in every row of a door whose two clocks coincide** — `open_play_ticks = open_ticks` and `close_play_ticks = close_ticks` (finding r39-a4: then every reversal, deferral, resumption and settling forms the two credits by the same arithmetic from equal inputs, so they never differ, and a forged row with `credit = 0` and `ccredit = 59` would open collision 59 ticks early) — and only then, for an unsettled non-deferred row, `K − since
  < playback − credit` **or** `K − since < completion − ccredit` (one stroke still owing; a row with both done would
  have settled at stage 6 of `K`), each a `u64` subtraction of operands already known ordered, never the sum `K −
  since + credit`, which a forged row at `K = u64::MAX − 2` with `since = 0` and in-range credits would overflow
  (findings r34-k1, r35-a1, r35-k4: a deferred close's held progress is bounded too; only its elapsed age is free) — a deferred
  row has no clip running and may be any age (a walker held in a gate for longer than both clips, or two zero-duration
  clips deferred on their first tick); `deferred = 1` ⇒ `target` closed and
  `settled = 0`;
  **the sensor fields** (finding r36-k1): `sensor_last ≤ K`; either `sensor_last = sensor_delay = 0` (never occupied)
  or `sensor_delay` is the exit delay of a sensor bound to the aperture (the largest one occupied so far); `by_sensor =
  1` ⇒ a sensor is bound to it and `K − sensor_last ≤ sensor_delay` (a later window's end would have cleared it at
  stage 6 of `K`), with `target` open or closed (closed by an order after the walker left, or by a close-and-lock while
  it stayed); a free aperture with no bound sensor and every lift-bound aperture have `by_sensor = sensor_last =
  sensor_delay = 0`, and a lift-bound one `locked = 0`; `target` never names an end the door cannot play unless it is
  the authored initial one.

### 6.3 Lifts: the rules run the lift

The rules own the lift's queue, doors, ground contact, departure and motion, from data and intents. **Since round 34
the phase machine follows the runtime's `FSCLift` step for step** (`SCLift.cpp`, Read; findings r34-a3, r34-k1, -k2,
-k3, -k6, -k7): its states, its queue (in insertion order, the destination kept until its arrival, the batching wait),
its choice of target only once the doors have closed, its request sources and their one gateway retry. Rounds 4–33's
own machine (a Gateway phase the lift ran itself, a sorted queue, a current-stop merge that restarted the dwell, fixed
door timers, a departure that waited for ever on a closed shaft door) is retired. What F8 adds is Declared and named
below: walkers in the leg's path hold the departure (no pushes, §4.5), and a door's settling is the canonical stroke of
§6.2. There is no lift grant (one session; finding r4-1): a call is the session caller's command. WP-P5's working
behaviour is kept: the cold first press at the hold opens the doors; the ground stop rests on the first surface below it.

- **Row**, per ship incarnation and lift, in this order: `phase u32` (0 Idle, 1 Closing, 2 Waiting — the runtime's
  `WaitingForGateway`: a destination chosen, the departure pending —, 3 Moving, 4 Opening, 5 Open — the doors open at
  `at`, the runtime's `Open`, which round 33 called Dwell), `at u32`, `at_offset i64` (the carriage's offset from the
  rest stop along the axis, s-units), `dest u32`, `to_offset i64`, `start u64` (the tick the phase began, in every phase; in
  Open the tick the doors finished opening, the runtime's `OpenedAt`), `n u32` (Moving: the plan's `N`; Open: `OpenWaitTime`;
  0 in Idle, Closing, Waiting and Opening, which end on their doors and the leg, never on a timer; finding r34-k1),
  `retry_stop u8` (the runtime's `GatewayRetry`: the stop + 1 whose one gateway retry is spent, 0 none; set at every
  Blocked check, **kept through a cancelled leg and every later phase**, cleared only by a departure — `Block` and
  `CancelStop` leave it, only `BeginLeg` resets it, `SCLift.cpp:343`, `:462–468`, `:500–510`; finding r36-k3: round 35's
  `retried` flag, reset on cancellation, granted a second retry to a stop requested again before any departure, and
  a flag could not remember the stop once `dest` returned to `at`), `dir i8` (the
  runtime's `Direction`: 0 until the first leg, then +1 or −1 **by position**, `BeginLeg`, `SCLift.cpp:352`), the
  **queue** — `count u8` (at most 5), then that many entries **in insertion order**, each `stop u8`, `source u16` (the
  call source + 1, or 0) and `since u64` (the tick it was queued) —, and `disp i64` (the carriage's signed
  displacement at the last completed tick, s-units; finding r7-6). The **initial row**: Idle at the rest stop with its
  offset, `dest` the rest stop, `to_offset = at_offset`, `start = n = 0`, `retry_stop = 0`, `dir = 0`, the queue empty,
  `disp = 0`; its apertures at their initial rows. **`dest` and `to_offset` always hold a canonical value** (finding
  r15-9): in Waiting and Moving the committed leg's (`to_offset` `dest`'s authored offset in Waiting, the ground
  contact or that offset in Moving); in every other phase `dest = at` and `to_offset = at_offset`.
- **A call**, `UC_LIFT_CALL` action 0 (25, §7.3), at stage 1, decided in the runtime's order (`RequestStop`,
  `SCLift.cpp:218`; findings r34-k6, -k7): (1) the stop must exist, and a nonzero `source` must be a call source of
  this lift that requests this stop, else `DENIED`; (2) **capacity before anything else**: with five entries queued
  and none for this stop, `DENIED` — the committed destination counts, since it stays queued until its arrival
  (`:223`); (3) the source's door verbs (below); (4) the stop is enqueued unless an entry for it exists — the first
  request for a stop keeps its source and its `since` (`Enqueue`, `:214`); `APPLIED`. **No call is merged and no dwell
  restarts** (round 17's merge is retired, finding r34-k6): a call for `at` is queued like any other, then consumed by
  the next Idle or Open arm (Idle by opening, Open by nothing more) or by an arrival.
- **Call sources** (finding r34-k3; the runtime's request provenance, `FSCLiftRequest`'s `Source` and `Interaction`).
  A press sends one interaction that reaches both the lift and doors (`SendInteractionIn`, `SCVehicleLifts.cpp:282`):
  the C2's Exit Ship row and its ground call button each request the ground stop **and open the belly hatch at the
  press**. An applied call with a source applies the source's door verbs at stage 1, in data order, each as "the lift
  sets `a`" (below; a toggle against `a`'s current `target`). A **bare call** (`source` 0: Ship Link, or a script's
  `sc.Lift.Request`) opens nothing, so a leg through a closed gateway that only bare calls requested is cancelled at its
  departure check (step 3), as the runtime cancels one (`SCLift.cpp:510`). A call refused for capacity applies no
  verb (Declared: the runtime would still deliver the press's door links; it differs only with five stops queued).
- **The close**, `UC_LIFT_CALL` action 1 (`FSCLift::CloseDoors`, `SCLift.cpp:313`, which the C2 automation issues at
  the lower deck before its ground call, `c2-lift.ps1:103`; findings r32-1, r34-k2): `stop` must be `at` and the phase
  Opening or Open, else `DENIED` (the runtime ignores it elsewhere). The lift sets the gate and `at`'s landing doors
  closed (§6.2, so a walker in a doorway defers it), and the phase becomes Closing (`start ← k`, `n = 0`); **the queue
  is unchanged**. What follows is the ordinary Closing (step 2): once the doors have settled closed, a target is chosen
  among the queued stops other than `at`, and with none the lift is Idle — where a queued `at` then reopens the doors,
  as the runtime does. Round 33's removal of a queued `at` and its Idle-at-once are retired. The C2 automation's case
  (an empty queue) leaves the lift Idle at the lower deck, doors closed, for its five-second interval.
- **Setting an aperture**: "the lift sets `a` open (closed)" writes `a`'s `target` and re-evaluates it at once (§6.2),
  with the occupancy deferral against walkers as stage 1 left them. Setting the target `a` already has changes nothing
  (the runtime's `DoorsAt` skips a door already at that end, `SCLift.cpp:253`).
- **Settled doors** (the runtime's `DoorsSettled`, `SCLift.cpp:266`): the gate and `at`'s landing doors have settled
  open (closed) when each has that `target`, is not deferred and has settled (§6.2's one settling predicate: its stroke
  has reached the playback ticks of every clip the door call started, finding r34-k8, and its collision stroke its
  completion ticks, finding r36-a3). Admission refuses a lift-bound door that cannot
  play both ends (§3.2, finding r34-k4), so the runtime's stuck-open branches (`:447`, `:473`) never arise.
- **Choosing a target** (`ChooseTarget`, `SCLift.cpp:326`): among the queued stops other than `at`, in queue order,
  the nearest **ahead** — `(o(s) − at_offset) · dir > 0`, `o(s)` the stop's authored offset — else the nearest; each
  distance `|o(s) − at_offset|` in s-units from where the carriage actually stands (a ground contact's offset
  included, finding r34-k7); comparisons strict, so a tie goes to the stop queued first. The chosen stop **stays
  queued** until its arrival or its cancellation.
- **The phase machine**, run each tick at stage 4 (§4.1), in lift order: **one arm per lift per tick**, as
  `FSCLift::Tick` runs one arm of its `switch` and returns (`SCLift.cpp:393–546`; finding r35-k1). Within an arm only
  the runtime's own nested operations run — an arrival opening the doors (`Arrive` calls `OpenDoors`), a cancelled leg
  returning to Idle (`Block`). Round 34's settling loop, which ran several arms in one tick, is retired: it made a
  closed Idle lift depart in the tick of the call, an Opening already open become Open at once and a zero-travel leg
  arrive in its departure tick, none of which the runtime does, and it made restore refuse states the runtime leaves
  between ticks. Each arm reads the doors as §6.2 gives them at stage 4 (a door's settling is its stroke at `k`). Every
  phase change records `start ← k`.
  1. **Idle or Open** (`SCLift.cpp:400–431`): (a) a queued `at` is removed; in Idle the lift then **opens** (below), in
     Open nothing more (the dwell is not restarted; findings r34-a3, r34-k6); the arm ends. **`at` has first priority**
     (finding r34-a3): it is consumed before any target is chosen. (b) Queue empty: nothing. (c) **Open** with a stop
     queued: when `k − start ≥ OpenWaitTime` and `k − queue[0].since ≥ QueueWaitTime` (the dwell, and the batching wait
     from the oldest request; finding r34-k7), the lift sets the gate and `at`'s landing doors closed: Closing. (d)
     **Idle** with a stop queued: choose a target: Waiting, with `dest` that stop and `to_offset` its authored offset.
  2. **Closing** (`:434–456`): its doors not settled closed: nothing. Settled: choose a target; one: Waiting with it,
     as in 1(d); none: Idle (a queued `at` then reopens the doors on the next tick's arm, as the runtime).
  3. **Waiting** (`:459–512`), in this order, the first that applies ending the arm:
     (a) **its own doors**: the gate or an `at` landing door not settled closed — on the arm's first run in this phase
     (`k = start + 1`, the runtime's `StateTime ≤ DeltaSeconds`, `:474`) the lift sets them closed; wait. So a Waiting
     entered from Idle at `K` with the authored, initially open gate still targets open at the end of `K` — the one
     arm of `K` was Idle's — and is closed by Waiting's first arm at `K + 1` (finding r36-a2: restore accepts that
     state).
     (b) **The shaft doors, one aggregate result** (findings r35-a3, r35-k5; `SweepLiftLeg`, `SCVehicleLifts.cpp:452`,
     whose scan returns `Blocked` at the first closed door and remembers `Wait` for a moving one, `:484–487`): over
     every aperture of the ship with the `door` role that is not a gate or a landing door of any lift and is not carried
     by this lift. A free door or gateway is in the way if either test holds:
     - Its `origin` (§3.2) lies in the leg's path box and outside the carriage's AABB where it stands, with the same
       inclusive bounds as the integer origin test. The path box is the enclosing AABB at `at_offset` and at `dest`'s
       authored offset.
     - Its closed collision triangles meet the path of the carriage's middle box and none meet that box where it
       stands. The middle box takes half the width and depth about the horizontal centre, and extends from the bottom
       to 2.2 m above it or the carriage top, whichever is lower. The narrower width clears the guide rails and the
       height covers a standing rider, including when the carriage's own rails are taller.

     The vehicle's immutable index records the offsets where each aperture meets the full box by origin or the middle
     box by collision, separately. A triangle gives one interval by exact integer separating-axis inequalities in
     quarter millimetres. Intervals are clipped to the admitted travel and merged per aperture. There are at most
     `L × N` triangle interval tests and 16-byte spans before merging (`L ≤ 16` lifts, `N ≤ 2²⁰` closed vehicle
     triangles), with sorting once at construction. Each departure test uses only an origin span and a binary search of the
     collision spans per indexed aperture. It uses the actual `at_offset`, including a ground-shortened arrival, and
     uses the same pack-derived index after restore.

     **Blocked** if any door in the way is closed (`target` closed and settled), else **Wait** if any is moving
     (§6.2: deferred or not settled), else **Clear**, independent of aperture order.
     Blocked: if `retry_stop ≠ dest + 1`, the opening verbs of the queued request for `dest` are applied again — its
     source's door verbs that open, each only to an aperture neither open nor moving (`RedeliverDoorLinks`,
     `SCVehicleLifts.cpp:425`); **in either case `retry_stop ← dest + 1`** (`SCLift.cpp:500–503`); one started: wait.
     Otherwise — the retry spent, or nothing to reopen (a bare call) — **the leg is cancelled** (`Block`,
     `SCLift.cpp:462`, `:510`): `dest`'s entry leaves the queue, Idle (`dest ← at`, `to_offset ← at_offset`;
     `retry_stop` **kept**, so the same stop requested again before any departure is cancelled at its first Blocked
     check without a second retry, as the runtime). Wait: wait.
     (c) **Walkers, F8's own** (Declared; the runtime does not look): only when the shaft doors are Clear, a walker's
     capsule other than a rider grounded on the carriage meeting the carriage's swept AABB over the leg (exact `i128`
     AABBs) makes the lift wait. A blocked leg is retried or cancelled whatever walkers stand in it.
     (d) **Departure** (`BeginLeg`, `SCLift.cpp:341`): the **ground contact**, then Moving: `dir ← +1` when `o(dest) >
     at_offset`, else `−1`; `retry_stop ← 0`; `(start, n) ← (k, N)` for `L = |to_offset − at_offset|`, with **`N = 0` for
     zero travel** (a contact within the skin), which arrives on the next tick's arm, as the runtime's zero-length leg
     does.
     **The ground contact** (findings r8-13, r35-a4; `GroundContact`, `SCVehicleLifts.cpp:574`): the leg's displacement
     — from `at_offset` to `dest`'s authored offset along the lift's axis — carried into **the ship's parent frame** by
     the ship's canonical rotation (F8-7) is the test: a leg shorter than **10 mm** (the runtime's 1 cm) or whose
     parent-frame +Z component is not negative has no ground contact (`:591`), so a ship rolled until its lift's local
     downward axis points up in its parent never stops on anything. Otherwise the carriage's box is swept along the
     axis toward `dest`'s offset against the parent frame's geometry (Deck and Hull; not this ship's own; after
     locality), and a hit counts only when it is not a start overlap and its unit normal `n̂` meets the leg's unit
     direction `d̂` with **`n̂ · d̂ ≤ −0.1`** (the runtime's filter, `:606–607`), so a wall the box grazes on the way
     down is passed and the pad below it stops the leg.
     **The cast is exact integer arithmetic, with no binary64 path** (finding r39-a1, replacing round 37's widened and
     narrowed binary64 tests and their exact fallback, and round 36's binary64 slab cast: three rounds in a row found a
     numerical hole in it — a lost hit at `t = 1`, then a winning axis chosen by a rounding, which stopped the leg on a
     triangle the filter rejects). It runs **in the ship's frame**, where the carriage box is axis-aligned and the leg
     runs along one pack axis `e_k` (§3.4: stops along exactly one pack axis): each candidate triangle's vertices are
     carried from the parent frame into the ship's frame by F8-7 (F4's integer carry, to the s-unit — the only
     rounding, and the cast is exact on the carried triangle; a dot product is the same in both frames, so the filter
     reads the parent frame's angle) and **rebased on the box's lower corner `lo` where the carriage stands**, so the box
     spans `[0, w_m]` on each axis, `w = hi − lo` in s-units (integers; no half-unit centre); the leg is
     `d = L · e_k`, `L` the signed travel to `dest`'s authored offset in s-units. The separating-axis test then uses, per
     triangle, the three box face normals, the triangle's normal `n = (v₁ − v₀) × (v₂ − v₀)` and the nine products
     `(v_j − v_i) × e_m` (zero vectors skipped; a degenerate triangle is dropped as everywhere), all exact integer
     vectors; per axis `a` the triangle's projection interval, the box's `[Σ min(0, a_m w_m), Σ max(0, a_m w_m)]`, and the
     speed `a · d = a_k L` give an entry and an exit fraction as exact rationals `gap ÷ speed`, compared by cross-multiplication. **The
     widths** (finding r40-a1: round 39 bounded the vertices by the swept box, but locality only proves a candidate's
     **AABB** meets it, so a vertex can lie anywhere in the admitted environment section, ±2²⁵ mm, §3.4): the cast's swept
     box meets a triangle's AABB, so its corner lies within `2²⁵ + 2e_q` mm of the section's origin per axis (it may
     itself start outside the section; finding r41-a4), and a rebased vertex is within §4.4's `2 · 2²⁵ + 2e_q < 2²⁶ +
     2²⁰ < 2²⁷` mm of the box's corner in the parent frame — `< 2⁴⁹` s-units — and F4's carry is a rotation plus a rounding to the
     s-unit, which keeps every carried coordinate `< 2⁵⁰`; `|L| < 2³⁸` s-units (64 m). So edges `< 2⁵¹`, `n`'s
     components `< 2¹⁰³`, the edge products' `< 2⁵¹`, every gap `< 2¹⁵⁶`, every speed `< 2¹⁴¹`, a comparison's products
     `< 2²⁹⁷`, the filter's `100 a_k²` against `|a|²` `< 2²¹³`, and the contact travel's `gap · L_a` `< 2¹⁹⁴`: one
     fixed-width signed **384-bit** integer (`I384`, six 64-bit limbs, in `uc-rules`) holds them all with margin, `i128`
     for the rest (review r40 reproduced a 260-bit comparison on admitted geometry, which round 39's `I256` would have
     overflowed). Per triangle, **exactly**:
     (i) **start**: overlapping or touching where the carriage stands — every axis's intervals meeting at `t = 0`,
     closed, **a flush start included** — is a start overlap and is never counted (the runtime's `bStartPenetrating`,
     "anything the box already overlaps where it stands", `:578`, `:606`); any positive starting distance is not;
     (ii) **detection**: a triangle the box meets at some `t` in the closed `[0, 1]` — the latest entry at most the
     earliest exit and at most 1 — is reported, at `t` = that latest entry; one it never meets is not;
     (iii) **the reported fraction** is the exact first contact: the box touches the triangle there and penetrates it
     at no earlier fraction. **The clearance the skin leaves depends on the incidence** (finding r37-a5): the leg is
     backed off along `−d̂` by `b = min(c, 1 mm)` of travel (`c` the contact travel below; `b < 1 mm` only when the
     contact lies within the skin and the leg clamps at its start), which separates the box from the counted triangle
     along `n̂` by `b · |n̂ · d̂|`, so the committed carriage is that far from it, less the floor of `c` (under one
     s-unit) — at least `0.1 b` under the filter, 0.15 mm for the `−0.15` wall of §10 at a full skin, 1 mm only
     head-on — and a zero-travel leg (`b = c`) keeps the starting distance it had, which (i) makes positive (finding
     r38-a6: clamping moves nothing; a 0.5 µm start is now detected, deterministically, not left to a tolerance band).
     No contract claims more: the carriage's clearance matters only for not starting its next cast in overlap, which
     (i) decides exactly;
     (iv) **the normal**: the axis whose entry is the latest — on an exact tie, the triangle's normal when it is among
     the tied axes, else the first tied axis in the fixed order (box faces `x`, `y`, `z`, then `(v_j − v_i) × e_m` by
     edge, then `m`) — oriented against the leg (`a · d < 0`): the triangle's face normal for a face contact, an
     edge–axis product for an edge contact (Declared, §12: the physics engine's edge normal is its own). The filter is
     the exact integer test `a · d < 0` and `100 (a · e_k)² ≥ |a|²` (`|n̂ · d̂| ≥ 0.1`), no boundary left to rounding.
     **The cost** (measured on the prepared `c2_hangar` environment with a throwaway scan outside the repo): of the
     hangar's 361,188 triangles, 142 `Deck` and `Hull` triangles have AABBs meeting a 20 × 20 m box around the C2's pad
     from 1 m below the pad to 10 m above it, which contains the carriage's swept box for the hold → pad leg; at 13
     axes and a few dozen `I384` products per axis that is well under a millisecond, and the cast runs **once per
     departure** (step 3d), not per tick, and only for a descending leg of at least 10 mm. The oracle is the same
     exact test written independently (big-integer rationals); review r37's `t = 1` fixture and review r39's face-entry
     fixture are oracle-equality tests (§10). The first counted hit's fraction
     gives the **contact travel** `c = ⌊t · L_a⌋` s-units (`L_a = |o(dest) − at_offset|`; toward the start, F8-17).
     **The authored stop wins within 0.1 mm** (the runtime's `FSCLiftLegPlan::Make`, `SCLift.cpp:101–114`, which takes
     a contact only when `0 ≤ c < L_a − 0.1 mm`, its `Tolerance` of 10⁻⁴ m): with `c ≥ L_a − 360,000` s-units (a hit at
     the authored stop or within its last 0.1 mm, decided on the integer `c`) there is no contact and `to_offset` is
     `dest`'s own offset; otherwise `to_offset = at_offset ± max(0, c − 3,600,000)`, the contact less the 1 mm skin
     (F8-17; the skin, which the runtime does not apply, is Declared, §12), toward `dest`. With no counted hit,
     `dest`'s own offset. So the endpoint test runs **before** the backoff, as the runtime's, and a shortened leg always
     ends more than 1.1 mm (3,960,000 s-units) short of its authored stop.
  4. **Moving** (`:516–535`): the carriage at `at_offset ± s(k − start)`; when `k − start ≥ N`, **the arrival**
     (`Arrive`, `SCLift.cpp:374`): `at ← dest`, `at_offset ← to_offset`; the lift sets the gateways whose `Arrived at`
     names `at` closed; the queued entry for `at` is removed (`:389`, finding r33-1's follow-up); **open**.
  5. **Opening** (`:537–544`): its doors not settled open: nothing. Settled: Open, `(start, n) ← (k, OpenWaitTime)`.
  **Open** (the operation; `OpenDoors`, `:290`): the lift sets the gate and `at`'s landing doors open; Opening
  (`start ← k`, `n = 0`). An Opening whose doors are already open becomes Open on the next tick's arm (finding r34-k1:
  round 33 waited a full `max(open_ticks)` there; finding r35-k1: not in the same tick).
- **The leg plan** uses WP-P5 §10's distance-based ramps and cruise. It uses the departure and contact-adjusted
  arrival offsets and the nearest path node inside the leg at each end. The plan's duration `T` is in seconds,
  `N = ⌈60T⌉`. The offset at elapsed tick `j` is the closed-form position at `j/60`, floored to s-units, with the
  cruise sampled by exact integer steps. `s(0) = 0` and `s(j) = L` for `j ≥ N`. The carriage is at `at_offset ± s(j)`.
  The plan is reconstructed from the row on restore. A Moving row's `n` and `disp` must match the new plan.
- **The carriage's offset and its stored displacement** (findings r6-11, r7-6). The row's **offset at a tick** is
  `at_offset ± s(k − start)` in Moving and `at_offset` in every other phase. The carriage's **displacement at tick
  `k`** is the signed difference along the axis between the offset the row gives **after** stage 4's arm and the
  offset the row gave **before** it (the row as tick `k − 1` left it). So the departure tick moves 0 (`s(0) = 0`), a
  descent is negative, and the arrival tick — whose arm replaces Moving by Opening before walkers read it — still moves its final
  `±(L − s(N − 1))`; a zero-travel leg moves 0 on its departure tick and on its arrival tick. The rider's support transport (§4.6) uses the two offsets themselves. Because the arrival overwrites
  the Moving row, the displacement **is stored in the row** (`disp`, below) and published from it as
  `UcLiftState.vel`, so a restored arrival tick publishes the same value as the live one.
- **Geometry.** The carriage's objects, authored at the rest stop, are translated by the carriage's offset (exact).
  Riders are carried by their support transport (§4.3, §4.6). **The carriage is never stopped by a walker, and never pushes one** (§4.5 is authoritative, findings r11-5, r26): the departure check
  keeps its path clear when a leg starts and its gate and landing doors stay closed while it moves; to a walker not riding it the carriage is an obstacle over its whole swept volume for the tick, and a walker it reaches anyway is overlapped and counted, not displaced (§4.5). Its own grid is not used (Declared). At the
  ground contact the rider leaves the C2's grid and relocates to the hangar frame; stepping off onto the pad drops it
  about 21 cm, within the leg gap.
- `IdlingPeriod` is carried and unused (finding r34-k11, declined as a state): the runtime's power-down after an empty
  interval (`SCLift.cpp:404–419`) changes no door, no carriage and no request — it is the `PowerUp`/`PowerDown` events
  and a state name for sound — so F8 does not claim to reproduce it; Part B's presentation may play those events from
  the published phase and queue. The machine above is the runtime's for doors, queue, target, departure and motion only.
- **Restore** checks (findings r34-k5 and the rows above): `phase` in 0–5; **every stop index in range before any is
  used** — `at`, `dest`, and each queued `stop` below the lift's stop count, each queued `source` zero or a call source
  of this lift that requests that stop; `count ≤ 5`, queued stops distinct, each entry's `since ≤ K` and the entries'
  `since` non-decreasing in queue order; `start ≤ K`; `dir` in −1, 0, +1, and **in Moving exactly `+1` when `o(dest) > at_offset` and `−1` otherwise**, never
  0 (finding r35-k2: `BeginLeg` always stores ±1, `SCLift.cpp:352`); `n` 0 in Idle, Closing, Waiting and Opening,
  `OpenWaitTime` in Open and the plan's recomputation in Moving with `K − start < max(n, 1)` (a zero-travel leg is
  Moving with `n = 0` only on its departure tick), the plan recomputed only after `to_offset` has passed the Moving
  leg check below; **`retry_stop`** (finding r36-k3) 0 in Moving (a departure clears it and nothing sets it before the
  next Waiting), and in every other phase 0 or a stop index + 1 below the stop count + 1 and **other than `at` + 1**
  (it names a leg's destination, never the stop it left, and `at` changes only by an arrival, after a departure has
  cleared it) — in Idle, Closing, Opening and Open it is the residue of a cancelled leg, and in Waiting it may name
  `dest` (a Blocked check ran, now or in a cancelled Waiting for the same stop) or another stop. **The between-tick states the one-arm
  rule leaves** (finding r35-k1) are all accepted and no others: Idle with a queue only when it was entered at `K`
  (`start = K`: from Closing with only `at` queued, or by a cancelled leg), since Idle's own arm leaves its queue
  empty; Open with `at` queued only when `start = K` (an Opening that ended at `K`), since Open's own arm removes it;
  Opening and Closing with `at` queued, Waiting and Moving with `at` queued (a call for the departure stop); in Waiting and Moving `dest ≠ at`, `dest` queued, and in Waiting `to_offset` `dest`'s authored offset;
  **in Moving, `to_offset` on the committed leg** (findings r36-a4, r36-k4), checked before the plan is recomputed from
  it: either `to_offset = o(dest)`, or the leg was long enough for a ground contact (`|o(dest) − at_offset| ≥ 10 mm`)
  and `to_offset` lies on the **closed segment from `at_offset` to `o(dest)`** — `at_offset` itself for a zero-travel
  contact — and more than 1.1 mm (3,960,000 s-units) short of `o(dest)`, as the 0.1 mm endpoint rule and the skin leave
  every contact (above). An endpoint behind the departure point or beyond the destination passed round 35's checks
  (`dir` from `o(dest)`, `N` from the absolute length) and would have made the arrival jump by up to the whole travel,
  past the admitted carriage step that bounds the swept prism; such a row is refused;
  in every other phase `dest = at` and `to_offset = at_offset` (finding r15-9); offsets within the admitted travel; the
  lift's apertures' targets consistent with the phase (finding r36-a2): the gate and `at`'s landing doors closed in
  Closing and Moving; in **Waiting** closed, except when Waiting was entered from Idle **at `K`** (`start = K`), where
  they are still as Idle left them — closed, or as authored — because Waiting's first arm closes them only at
  `K + 1` (step 3a); open in Opening and Open; in Idle closed, or as authored before the lift first sets them; and
  **their rows, not only their targets, in Moving and Open** (finding r40-a3): in **Moving** the gate and `at`'s landing
  doors are **settled closed** (`target` closed, not deferred, `settled = 1`) — the departure required exactly that
  (step 3a) and nothing may write them while the carriage moves —, and in **Open** settled open (`target` open, not
  deferred, `settled = 1`), since Opening ended only when they had settled and nothing writes them before Closing; a
  deferred close in Closing (a walker in the gate) stays legal; **`dir = 0` only at rest** (finding r40-a4): only a
  departure writes `dir`, always `±1` (zero-travel legs included), so `dir = 0` requires `at` the rest stop and
  `at_offset` its authored offset — a lift that has never left — whatever the phase (a call or a cancelled leg before
  any departure stays legal); **`disp`**
  (findings r7-6, r8-5): in Moving with `j = K − start ≥ 1`, exactly `±(s(j) − s(j − 1))`, signed by the leg; **zero** in Moving at `j = 0` (the departure tick: the previous arm was Waiting's, and `s(0) =
  0`) and in every stationary state (finding r37-a6: Idle, Closing, Waiting and Open, and Opening with `start < K`,
  whose last arm moved nothing — under the one-arm machine no arrival and redeparture share a tick, so round 35's
  allowance there admitted a forged `disp` that `UcLiftState.vel` then published); the one bounded case is **Opening
  entered at `K`** (`start = K`), which an arrival may have entered after overwriting its plan: `disp` 0 (an Opening
  entered from Idle, or a zero-travel arrival) or of `dir`'s sign (the leg just ended) with `|disp|` at most the plan's
  **final step bound** `max(60v, ⌈span/6000⌉)` s-units, where `v` is `MaxSpeed` in µm/s and `span` is the lift's
  entire authored path in s-units. The speed within a ramp is between its segment's base speed and `MaxSpeed`.
  A short segment can use its entire length to ramp up and arrive without a braking phase. The bound also applies
  when the arrival row has discarded the moving leg's endpoints.

### 6.4 Timers, never sums (finding r5-12)

Every timed state of Part A stores the tick it began and its duration, and tests elapsed ticks: input latches
(`latched_at`, `hold_ticks`; live while `k − latched_at < hold_ticks`), sensor windows (`sensor_last`, `sensor_delay`),
aperture clips (`since` with `credit` and `ccredit` against the aperture's playback and completion ticks), lift phases (`start`, `n`) and the batching
wait (each queued request's `since` with `QueueWaitTime`). `start ≤ k` is an invariant
(set to the current tick; restore checks it), so `k − start` never underflows, and **no deadline is ever formed as a
sum**, so none overflows: every clip comparison is evaluated as `k − since` against `duration − credit` (and
`duration − ccredit`), with the credit checked against its duration first (finding r37-a7: live, an unsettled row
keeps `k − since` below the 7,200-tick bound on every clip and playback tick, §3.4, but restore meets forged rows near
`u64::MAX`, where the sum `k − since + credit` would overflow; the brief's other formulas write the sum for
readability and mean this form). **F8's timers add
no exhaustion condition** (finding r34-a5): **F6's whole-call preflight is retained unchanged** (WP-F6 §8.1, the host's
`preflight`): before a call advances the session by `n` ticks it checks, for the whole call and before any mutation,
the tick counter, the event watermark at `UC_EVENTS_PER_TICK_MAX` a tick, the publication serial with one kept in
reserve for `uc_stop`, and a bound session's registrar final tick, and refuses with `UC_INVALID`. Every state a
completed tick leaves restores, including a lift whose plan would end beyond `u64::MAX`. Published timers are published as start and duration (§7.4). Part B follows the same rule for its timers
(remount, transitions, §15.2).

## 7. Commands and publication (ABI v3.4, PR 2)

Record versions stay 3; every new record and array follows F1's extension rule; no existing record, array or call
changes its layout or meaning for existing callers. F8 emits no new `UcEvent` codes (72 onward stay free) and no tagged
receipt results.

**Capabilities**:
- `UC_CAP_WALK` = 131,072 (bit 17), **advertised by PR 2**: the walker kind, `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`, the
  sensors and the lift phase machine, `UcWalker` (Part B's bytes zero), `UcLiftState`, `UcAperture`, `UcStatus`,
  `UcBuffers` and `UcPublication` v3.4.
- `UC_CAP_WALK_GRANTS` = 262,144 (bit 18), **reserved** for Part B (PR 3); PR 2 never advertises it.
- **Bit 16 (65,536) is `UC_CAP_FP_MODE`** (finding r36-a1), advertised by every library since the merged PR #105
  (`crates/ucsim/src/records.rs`); rounds 5–35 had given it to walking, so a PR 2 client would have read walking support
  into a library that predates walkers. PR 2 advertises `UC_CAP_FP_MODE | UC_CAP_WALK` beside the earlier bits.

### 7.1 `UC_CREATE` for a walker

Kind 3 (`UC_KIND_WALKER`), content = actor ordinal, frame, the feet (mm), velocity (mm/s; each axis within ±100 m/s
after conversion, else `DENIED`; the feet within ±2²² mm of the frame's origin, else `DENIED`), orientation (a yaw quaternion, else `DENIED`). In a bound session the
requested id must be `UcConfig.actor` (`UC_BAD_COMMAND`). The walker starts Walking, Stand, `pose_epoch` 1, airborne.
`UC_CREATE` of a ship is `DENIED` when it would exceed the reserved aperture or lift totals (§2.4).

**The orientation, canonically** (finding r8-11), in this order: (1) F4's conversion (`Quat::from_raw`,
`rotation.rs:62`): all zeros is the identity, anything else is normalised and canonicalised; (2) a pure yaw is required
— the canonical quaternion's `x` and `y` both 0 — else `DENIED`; (3) `facing` is its yaw, `atan2` to µdeg, half away,
mod 360° (F8-12); (4) the stored and published `orientation` is **F8-3's quaternion of that `facing`**, never the input.
So F4's accepted `[0, 0, 1, 2³⁰]` (a yaw of about 0.10672 µdeg) gives `facing` 0 and the identity orientation, which
the create's publication shows and restore accepts (§2.4).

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
| `UC_DOOR_ORDER` (24) | the ship incarnation: `entity` (also the lane), `generation`; `frame` and `frame_epoch` zero | `actor u64` (0), `aperture u32` (8), `action u32` (12: 1 open, 2 close, 3 lock, 4 unlock, 5 close-and-lock, 6 open-and-unlock), `access u32` (16: the per-target authorisation of linked verbs, §6.2, finding r34-a2; reserved and 0 in PR 2, nonzero `UC_BAD_COMMAND`; bit 0 defined by Part B) |
| `UC_LIFT_CALL` (25) | the ship incarnation, as above | `actor u64` (0), `lift u32` (8), `stop u32` (12), `action u32` (16: **0 call** a stop, **1 close** — the runtime's `CloseDoors`, finding r32-1; 2 and above reserved, `UC_BAD_COMMAND` at admission), `source u32` (20: 0 a bare call, else the lift's call source + 1, §6.3, finding r34-k3; nonzero with action 1 `UC_BAD_COMMAND`) |

- **One subject.** The header names the ship, which is also the duplicate lane (WP-F1 §2: the lane is the header's
  `entity`), exactly as `UC_DEMAND` (WP-F4 §3). The acting actor rides in the payload: `actor ≠ 0` at admission, and a
  bound session requires `actor = UcConfig.actor` (`trusted_ok`, as `UC_DEMAND`'s pilot), else `UC_BAD_COMMAND`. The
  actor's walker need not exist or be aboard (an order from Ship Link while seated, or with no walker in the session).
  Every other byte zero; `frame`, `frame_epoch` nonzero is `UC_BAD_COMMAND`.
- **Names.** Command 24 is `UC_DOOR_ORDER` and 25 `UC_LIFT_CALL`; the registrar's resource constants `UC_DOOR` = 2 and
  `UC_LIFT` = 8 keep their meaning.
- **Execution**: F1's lookup and fence first — a ship never created is `DENIED`; a generation that is no longer current
  (the ship destroyed, or re-created since) is `STALE`; then the aperture (lift, stop) ordinal must exist, an aperture
  must not be lift-bound, an order runs §6.2's execution order (finding r38-a7) — an order for the end the aperture already targets is `APPLIED` with only its lock change before playability is looked at, and only an order that would move the door to an end it cannot play is `DENIED` —, and a call must pass §6.3's rule (its source matching its stop, then room in the queue — the committed destination counted), a close its phase, else `DENIED`; otherwise `APPLIED`. Result 0.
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
  a lift-bound aperture ordered: `DENIED`; kind 23: `UC_BAD_COMMAND` under PR 2; **the execution order through the ABI**
  (finding r38-a7): an open-and-unlock for a locked door authored open whose open end is not playable — `APPLIED`,
  unlocked, `target` unchanged, no link run, recovered exactly by `uc_lane_receipt` with one request outstanding;
  the same door ordered closed when its close is unplayable — `DENIED`, its row unchanged. **The stationary close** (findings r32-1,
  r34-k2), on the C2 from Open at the lower deck, each case with a walker standing in the gate for 90 ticks of the close
  and checkpointed during the close and restored, equal to uninterrupted execution: `UC_LIFT_CALL` action 1 for that
  stop — Closing, the gate and landing door closing (each timed from the order, its stroke from where it stood), the
  queue unchanged, the carriage's displacement 0 at every tick; then, by the queue at the close: **empty** — Idle once
  the doors have settled closed, displacement 0 for 300 ticks, then the ground call from the ground call button's
  source, `APPLIED`, the belly hatch opening on that tick and the leg departing once it has settled open, stopping at
  the pad's contact; **`[at]`** (a call for the current stop made during Opening) — Closing, then Idle, then the doors
  reopened and the lift Open again, as the runtime; **`[at, top]`** — Closing, then Waiting for the top stop with `at`
  still queued, then on the top arrival Open, and `at` served afterwards; **a nearer call during Closing** — with the
  top stop queued at the close and the ground stop called mid-close (after the source's hatch has opened) under
  `dir = −1`, the target chosen once the doors have closed is the ground stop, not the stop queued first. On a
  synthetic lift with zero-duration doors and a stop queued, the lift is Waiting at the close's tick and departs on the next (one arm a tick). Action 1 in Idle,
  Closing, Waiting or Moving, or naming another stop — `DENIED`; action 2 — `UC_BAD_COMMAND`. This is the step PR 4 ports from `c2-lift.ps1` through canonical state.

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
  u32` (24), `phase u32` (28), `at u32` (32), `dest u32` (36), `retry_stop u32` (40; the stop + 1 whose gateway retry is spent, 0 none; `retried` until round 36, finding r36-k3, `blocked` until round 34), `duration u32` (44, the row's `n`),
  `start u64` (48), `offset i64` (56, s-units from the rest stop along the axis, in the ship's frame), `vel i64` (64,
  v-units = s-units per tick, the ship's frame: the row's stored `disp`, §6.3), `queue u8[5]` (72: the queued stops + 1 in insertion order, then zeros; finding r34-k7), reserved (77–79).
  Every lift of every live ship (≤ 4,096).
- **`UcAperture`** (48 bytes, ship then aperture order; `generation u64`): `size`, `version` (0, 4), `ship u64` (8),
  `generation u64` (16), `aperture u32` (24), `collision_open u8` (28), reserved (29: `effective_open` until round 36, zero; finding r36-k1), `target_open u8`
  (30), `locked u8` (31), `deferred u8` (32), `by_sensor u8` (33; `demand` until round 36), `settled u8` (34), `lift_bound u8` (35), `credit u32`
  (36; finding r34-k1), `since u64` (40). Exactly the rows that differ from their initial row (§2.4's rule; ≤ 65,536). Unreal presents
  mapped doors from it. `collision_open` is the collision the row gives at the published tick after stage 6 (what
  walkers of the next tick read until stage 1 changes it).
- **Every published field is stored state or a pure function of it** (round 7's sweep): `UcLiftState.vel` is the stored
  `disp`, never recomputed from a row settling has overwritten; `start`, `duration`, `phase`, `at`, `dest` describe the
  settled row; `UcAperture`'s fields are the row's; `UcWalker`'s are the walker part's. Layout asserts in Rust and C
  for every record and stride (F1's `size`/`version` rule).
- `UcStatus` v3.4 (104 bytes) appends `walk_carry_refusals`, `walk_overlaps`, `walk_blocked` and `registrar_skips`
  (`u64` each; `registrar_skips` is Part B's and zero in PR 2). **They are host diagnostics** (finding r24-5), like
  F1's `dropped_sends`: the **unit is the walker-tick** — each counter adds at most one per walker per tick, however
  many triangles, iterations or stage-6 checks found its cause that tick; the **lifetime is the session handle** — zero
  at session creation and **reset to zero by every successful `uc_restore`**, which installs a new state and counts
  from its tick; they saturate at `u64::MAX` (unreachable: 2⁶⁴ walker-ticks); and they are **not state**: not in the
  registry encoding, the state hash or checkpoint v7, so restored and uninterrupted hosts agree on each tick's
  **increments**, not on totals. No Part A caller needs cumulative equality (the corpus and the conformance witnesses
  read the state hash and publications); a caller that does would encode them in a later checkpoint version.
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
scenario's). `c2_hangar`: `"player": {"camera": "first", "start_seat": "<the C2 pilot seat's pose id>"}`; every `start_seat` is a
**full pose id**, compared exactly; **start resolution requires exactly one `Seat` pose of the primary vehicle's section
with that id** (none or several refuses prep and the deep check, naming the candidates; finding r14-2);
`phase1_route`: the Golem's (§5.3). (The hangar-waypoint alternative is dropped: its labels come from scene-manifest
entities, panels and inventory records that no pack carries.)

**Seated and standing starts** (impl PR 2, implementation note i29; the coordinator's decision on i28, confirmed by the
owner 2026-12-03). A scenario whose `start_seat` names a seat starts the player **seated** in it
(`"start_mode": "seated"`, the default): **no walker exists at prep time**, and prep validates the seat only — its full
pose id resolves to exactly one `Seat` pose of the primary vehicle, the seat is a **pilot seat** (its saved seat record in
`vehicles[0]`'s level a driver's, `SCPrepareDeep::StartSeatProblem`; the packs carry no role), and its **exit route is
present** (its `interior` seat row) — and requires **no floor under the exit end in the vehicle's own section**. The
player may leave the seat **at any time**; the exit is **never refused for want of a floor or of gravity**
(`World::seat_exit`, `uc_rules::walk::start::exit_pose`; Part B's `UC_SEATING` exit creates the walker there):
- the walker's **frame** is the ship's unless its capsule at the exit end meets §5.2's exit condition, then the ship's
  parent; its **contact set** is its full one there (the ship, the parent's geometry — the pad the ship rests on, a
  hangar deck — and the ships near it), at the ship's pose **as the session holds it** (no rest rule: F7's is not
  needed);
- its **feet**: where gravity pulls toward −Z and the initial support query (steps 2–4 below, at the rounded millimetre)
  finds a floor within the step span, on that floor, **created grounded on it** (review r1 of PR #107, finding 2: never
  left to the first tick's crossing) with `support_vel` **the floor point's velocity at the feet from checkpointed
  state** — the point at rest in its member's frame, moved by its carriage's stored `disp`, carried into the walker's frame
  by the same carry as the exit point, so a walker created on the seat's own moving deck starts at rest relative to it
  (Astra r3 of PR #107, finding 1: review r2's previous-tick transport needed the tick's pose cache, which no checkpoint
  holds, so a restore just before the exit changed it) — the floor's selection testing each candidate at the feet it gives
  (r3, finding 5) and skipping one moving faster than `V_sup` there, as the motor's probe does (review r2, finding 2);
  the query and the creation one step (r3, finding 15); otherwise the exit end rounded
  to the millimetre per axis, half away, **airborne**, and the motor's ordinary airborne law takes over: it **falls**
  under its frame's gravity (a ship hovering, an exit over a gap — "that is on the player"), or at **exactly zero
  gravity** (the canonical value stage 2 hands the motor: a ship frame's grid gravity, F5's body gravity; no threshold)
  **drifts** with its exit velocity — Phase 1's placeholder for EVA (§12, §16);
- its **velocity**: the **transport velocity of the exit point** on the ship — the exit point at rest in the ship's frame
  carried into the walker's frame by the frame links exactly as the walker relocation carries a walker (§5.2: the ship's
  velocity plus `ω × r`), zero when the walker stays in the ship's frame;
- its **facing**: the exit rotation's forward axis carried into the walker's frame (F8-12's heading).
The exit is refused only for the seat's own data, for a pose or velocity a walker cannot hold (its final feet within ±2²² mm — review r1, finding 4 — and ±100 m/s per
axis), for a vertical forward axis, or when the standing capsule at the exit meets geometry (Part B's SeatHold, B1).
A **standing** start (`"start_mode": "standing"`: a walker created at the exit end) and the **exit witness** of a seated
start (`"exit_witness": true`; `c2_hangar`, whose C2 pilot exit lands on the C2's own deck) run §8's **strict**
derivation below on the vehicle's own section and record the exit's feet and facing; the support, first-tick and facing
checks apply to them, and to nothing else. The record's `player_start` is `{"vehicle_index": 0, "seat": <id>, "mode":
"seated" | "standing"}`, plus `"feet_mm"` and `"facing_udeg"` exactly for a standing start or an exit witness.

**Every first-person scenario has a prepared start** (finding r10-13). Part B's driver seats the player at
`player_start` (§16 B5; a standing start creates the walker there), so a first-person scenario without one would have no
player. From PR 2 the rule is checked
**at three boundaries, each with only what it has** (finding r11-10):
- **Source load** (`FUCScenario::Parse`, and `scenario-verify`'s parse of the embedded definition): a definition whose
  **effective** camera is first — `player.camera` `"first"` **or absent** (first is the default, `UCScenario.h:74`) —
  must name a nonempty `start_seat`; a string check only, since a clean first prep has no vehicle content yet and
  record-only startup (`record_only_startup.ps1`) parses the embedded definition with the packs moved away.
- **Prep and the deep check** (`scenario-start`, `-run=SCPrepare -Check`): the seat id resolved to a `Seat` pose of
  the primary vehicle's `interior` section with its exit route (refused there if it names none), a pilot seat by
  `vehicles[0]`'s saved seat records (at prep; the deep check's level digest binds them), and for a standing start or
  an exit witness the exit derived and re-derived
  (impl PR 2, note i29).
- **The shallow record check** (`FUCPrepared::Problem`, the game at load, record-only startup included): `player_start`
  present exactly when the definition names `start_seat`, its `vehicle_index` 0, its `mode` the definition's, the exit's
  feet and facing present exactly for a standing start or an exit witness, and its recorded seat id **equal to the
  definition's `start_seat`** — identities only, no pack read. PR 2 migrates every checked-in first-person definition: `c2_hangar` and `phase1_route`
(above), `phase1_clearance` (the C2 pilot seat), and **`golem_showcase`** (`"start_seat": "child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot"`, the Golem
pack's one `Seat` pose, by its **full pose id**; its loadout and weapons are presentation and unchanged, the walker unarmed, §3.1.1). A
non-first-person scenario may omit `start_seat`; without it no walker is created at startup.

**The route is split into a flight scenario and a clearance scenario, in PR 2** (findings r8-1, r9-2, r9-3). The
checked-in `game/Config/Scenarios/phase1_route.json` serves two purposes that now conflict: F7's clearance runs need
the C2s where they are (the pilot C2 on the large hangar's pad in environment 2, a second C2 on Lorville's only pad in
environment 1, WP-F10's verification record), and F11's flight needs the Golem as the pilot ship, starting on Green
Glade's exterior pad (environment 0), with **Lorville's one pad free** for its touchdown. A removal before touchdown
would make the flight depend on a scripted step; a separate configuration keeps each run's content fixed. So PR 2:
- **adds `phase1_clearance.json`**, today's `phase1_route` definition under a new id (the C2 as `vehicle` and
  pilot on the large hangar's pad, `start_environment` 2, the second C2 at Lorville, the Golem on the exterior pad),
  verbatim except for `player.start_seat` (the C2 pilot seat's, as `c2_hangar`'s; the rule below): the scenario F7's
  clearance runs and the contact gate use;
- **migrates `phase1_route.json` to the flight scenario**: the same three environments and world (so the prepared
  world, terrain and environment packs are unchanged), `"vehicle": "DRAK_Golem"`, **`"start_environment": 0`** (Green
  Glade's exterior, where the Golem's pad `46d590e9-…` is; `FUCScenario` requires the pilot's landing area in the start
  environment, `UCScenario.cpp:305`), **one placement**, the Golem on `46d590e9-…` with `"pilot": true`, and `"player":
  {"camera": "first", "start_seat": "child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot"}` — the **full pose id** of
  the Golem pack's one `Seat` pose, as the writer builds it (`<seat entity's id>/<bone>`, `sim_pack.rs:303`), never the
  bone name `pos_sit_pilot` alone, which matches no pose (finding r14-2; Astra decoded both prepared Golem packs). Lorville's pad `49ea16e7-…` and the large hangar's `4cb68bf3-…` carry no ship;
- **gives the contact gate an explicit vehicle, end to end** (findings r9-3, r10-11). Today both halves follow the
  pilot: the script (`contact_gate.ps1:44`) and, independently, the PIE gate, which probes `V->GetVehicle()` against
  `Record.VehicleLevel` (`UCContactGateTests.cpp:823`). The migration would silently turn them into Golem queries, and
  in `phase1_clearance` the C2 is both the pilot and a second placement, so a name alone cannot select it. So:
  - **Selection** (the script): `-Vehicle <record>` picks the record's `vehicles[]` entry by record name, required when
    the record has more than one vehicle. When that vehicle has placements, **one placement is resolved**: by
    `-Placement <id>` (the record's placement id) when given, else the one placement of that vehicle in the selected
    environment (`-Environment`, default the start environment); none or several is refused, naming the candidates. A
    vehicle with no placement (`c2_hangar`) needs neither.
  - **Passed through to PIE**: the script adds `-UCContactVehicle=<vehicles index>` and `-UCContactPlacement=<id or
    -1>` beside `-UCContactEnvironment=`. The PIE gate reads them (absent: today's pilot, for old callers); it probes
    the selected placement's ship (the scenario's spawned ship for that placement, or that vehicle loaded in place of
    the pilot's when the scenario does not spawn it, as it already switches environments), and takes the expected level
    and pack digest from **`Record.Vehicles[index]`**, not `Record.VehicleLevel`.
  - **Verified before any probe**: the streamed package of the probed ship equals the selected entry's level, its level
    digest is the record's, and the Rust half's pack and `pack_digest` are the same entry's (the run's `environment.txt`
    and `UCCONTACT_LEVEL` lines name the vehicle index, the placement id and both digests); a mismatch runs no query.
  - **The placement, observed, not echoed** (finding r11-11). Two C2 placements share the vehicle index, streamed
    package, level digest and pack digest, so those checks cannot tell them apart, and echoing the requested id would let
    a gate that still probes the pilot pass the Lorville run. Before any probe the gate checks two observations of the
    actor it will probe: (1) **its placement binding**, the placement id the scenario subsystem recorded on that actor
    when it spawned or loaded it for a placement (an actor property set at spawn, read back from the actor; never the
    command line), equal to the selected id; and (2) **its pose against an independently derived resting
    transform** (finding r12-3). The root is not at the pad: F10 records a `Pad` pose and leaves the ship's resting
    pose to F7 (WP-F10 §4 step 4), and the prepared packs put the lowest gear point **16,265 mm** below the C2's root
    and **2,643 mm** below the Golem's, so comparing the root with the pad would refuse a correctly landed ship and
    could accept one sunk into the floor. The **resting transform** of a placement is computed by one Rust function
    (`uc_rules::placement::resting`, Declared until F7's rule lands, which replaces it if different): the `Pad` pose's
    orientation, and the translation that puts the vehicle's gear support points (its contact section's `supports`) on
    the environment's `Deck` surface beneath them — the lowest gear point, cast down from above the pad in the selected
    environment's contact section, 1 mm above the first surface it meets — with every gear point at most 2 mm below
    that surface and none enclosed by a `Deck` object (its surfaces crossed an odd number of times above the point and
    an odd number at or below it, each object's crossings counted by distinct height and without its winding: review
    r1 of PR #107, finding 5; r2, finding 4; an overhead roof encloses nothing). The gate (through `uc-bot`, which already loads both packs) computes it for the selected placement and
    requires the actor's root, relative to the selected environment's frame, to equal it within 2 cm and 0.1° (F10's
    witness tolerance), and to differ from every other placement of the same vehicle by more than that; and it checks
    the actor's gear points, carried by its observed transform, against the posed surface (none more than 2 mm below
    it). A spawn that does not rest the ship this way is reported before PR 2 merges, as a finding for F7. Either failing runs no query and names both identities.
    **Negative case**: the Lorville run (`-Vehicle CRUS_Starlifter_C2 -Environment 1`) handed the pilot C2's actor
    (a test-only override of the actor the gate resolves) fails before any probe on both checks.
  The clearance runs call it with `-Scenario phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2` (the pilot, in
  the large hangar) and `-Environment 1` (the second C2, at Lorville), and the Golem with `-Scenario phase1_clearance
  -Vehicle DRAK_Golem -Environment 0` (its one placement; finding r16-8).
- **gives each scenario its own terrain artifacts** (finding r11-1). Both scenarios name the same Lorville terrain
  frame and 16-texel window, and F10 names the terrain level by frame and window alone
  (`FUCPrepared::TerrainLevelPath`, `UCScenario.cpp:762`), so both records would point at **one** level and one stamp —
  while their bundle digests differ (only `phase1_clearance` holds the C2s) and the stamp records one bundle digest
  (`SCPrepareTerrain::StampProblem`, `SCPrepareTerrain.cpp:185`). Preparing the second scenario would rewrite the stamp
  and fail the first one's deep check. PR 2 **scopes the terrain level by scenario**: `TerrainLevelPath(scenario, frame,
  texels)` puts the level under `/Game/SC/Terrain/Maps/<scenario>/` and adds the scenario id to its hashed key, so
  each record has its own level and stamp, and **F10's bundle-digest check is kept unchanged** (each stamp records its
  own scenario's bundle digest; the deep check regenerates the mesh from its own bundle). The glb is the same bytes for
  both (it depends on the world and terrain sections only), so the cost is a second copy of the terrain level; sharing
  one level keyed by the mesh digest was weighed and rejected, because it would drop the bundle binding F10's stamp
  exists for. The deep check re-derives the scoped path, so a record naming another scenario's terrain level is
  refused. **Acceptance**: prepare `phase1_route` then `phase1_clearance`, and `-Check` both; then the reverse order
  from a clean terrain directory, and `-Check` both again; each run's two records name different terrain levels whose
  stamps carry their own bundle digests.
On **the prepared `phase1_route` record that F9 and F11 consume** (prep's normal output, §3.5), PR 2 asserts: `vehicles[0]`
is `DRAK_Golem`; the one placement is the pilot's, on `46d590e9-…`, in `environments[0]`; `environment_level` is Green
Glade's exterior level (`reststop_ext_rs_ext_hur_l1_…`) and `vehicle_level` the Golem's; the traversal clips the record
names are prepared for the Golem's seats and ladders (the deep check re-derives them); `player_start`'s seat resolves
in the Golem's `interior` section; no placement occupies Lorville's pad. On the prepared `phase1_clearance` record it
asserts the three placements of WP-F10's verification record, unchanged. PR 4 asserts that the walker's spawned ship
is the Golem placement's incarnation (§16 B5). The split amends WP-F10 (the scenario definitions), WP-F7 (its clearance
runs move to `phase1_clearance`) and WP-F11 (its flight starts from the migrated `phase1_route`, Lorville's pad free)
(§14); the coordinator confirms it with F7's and F11's owners before PR 2 merges.

For a **standing start or an exit witness** (note i29; a seated start stops after the seat's resolution and exit route),
prep runs `scviewer scenario-start` (new, archive-free): it takes the exit end from the primary vehicle's `interior`
section and grounds it **against that vehicle's own section** (the ship frame's member 1, which needs no placement of
the ship) by **the initial support query** (finding r14-6; there is no support yet, so neither the coplanar exception
nor `z_S(c)` of the grounded step test applies):
1. **Reference and interval.** The reference height is the **authored exit end's** `e_z`; the probe (§4.6's sphere,
   `r_g`) sweeps down at `e_xy` from `e_z + g + 1 mm` to `e_z − g`, start contacts kept; a triangle is admissible when
   it is walkable and its contact satisfies `e_z − g ≤ c_z ≤ e_z + g_s` (the step limit, finding r15-2).
2. **Ordering.** §4.6's stable sort and anchored groups; the first group with an admissible triangle wins, its least
   admissible key is the support `S`, and `S` supplies `c_z` and the plane; so of two competing floors within the
   interval the higher (met first) is taken, and a sloped floor is followed by its own plane.
3. **Horizontal rounding first.** The authored exit end is read in micrometres from the pack (§3.6; finding r15-3, so
   the authored query and the rounded one see different positions); the feet's `x`, `y` are rounded to the millimetre (half away), and the query is
   **repeated at the rounded `x`, `y`**, which must select the same `S` (else prep refuses: the exit end sits on a
   seam or an edge within half a millimetre — reported with both supports).
4. **Height.** `z* = min(c_z, z_p)` at the rounded `x`, `y` (`z_p` the plane of `S` there), rounded **up** to the
   millimetre, so the feet never sink, and at most 1 mm above the floor.
5. **Final checks**, at that millimetre pose: the standing capsule clear in the same section (§4.5's start contact, no
   penetrated or touching triangle) and the stance clearance above `S` — and `UC_CREATE` there is airborne for one tick
   and lands on `S` on its first tick (`h₀ ≤ 1 mm`, the fall crossing the plane). **That landing is executed, not
   assumed** (finding r32-5): `scenario-start` and the deep check run the motor's first tick from the created walker
   (zero input, the frame's gravity, the pack's geometry) and require it to end `grounded` **on the selected triangle
   `S`**, else refuse naming the seat; the initial query's probe reaches farther than the first tick's (it descends a
   full leg gap from the exit end), so feet at floor height 100 mm beyond a flat ledge can select the ledge's edge while
   the first tick, falling 2.725 mm, ends with its probe about 157.96 mm from that edge and no support.

6. **Facing** (finding r20-6). The exit end carries a full rotation; `UC_CREATE` takes a pure yaw (§7.1). The facing is
   the **ship-frame heading of the exit rotation's forward axis** (its +X, the pack's forward, carried by the composed
   exit rotation into the ship frame): its XY projection's `atan2`, to µdeg, half away, mod 360° — F8-12's rounding,
   so a pitched or rolled exit keeps the heading it points along. A **vertical** forward axis (`|xy|` below `10⁻⁶` of
   its length) has no heading, and prep has no previous facing to keep (the relocation rule's fallback, §5.2, does not
   apply), so **prep refuses it by name** ("the exit end of `<seat>` faces straight up or down: no start heading"),
   as the deep check does; `player_start`'s facing is then exactly the create's `facing`, published unchanged by the
   first tick.
It writes
`player_start` (`vehicle_index` 0, the seat's pose id, the mode, and for a standing start or an exit witness the feet in
mm in the ship frame and the facing in µdeg; as JSON `{"vehicle_index": 0, "seat": <id>, "mode": "seated" | "standing",
"feet_mm": [x, y, z], "facing_udeg": n}`, impl PR 2, note i29) into the prepared record. The game's record check, the
deep check and `scenario-verify` require it exactly when the definition has `start_seat`, with `vehicle_index` 0 and the
definition's mode, and the deep check re-derives the exit where it is recorded. (Impl PR 2: the steps are
`uc_rules::walk::start::prepared_start`, the motor's own probe, cast, stance clearance and first tick on the vehicle pack
alone; `scviewer scenario-start` prints them for prep, and `scenario-verify`, which the deep check runs, re-derives the
start from the record's packs.) For a standing start or an exit witness, a seat whose exit end is blocked or has no floor
within the span refuses prep (a seated start needs neither: its exit's floor is the runtime's); a `start_seat` that names
no `Seat` pose of the primary vehicle, or no pilot seat, or a seat without its exit route, is refused by prep and the deep
check (not at source load, which has no vehicle content; finding r11-10).

**Resolution to the spawned incarnation** is PR 4's (Part B, B5; it needs F9's placed identities): the player is seated
(or, standing, the walker created) in the ship frame of the primary vehicle's incarnation — in `c2_hangar` the one ship
the scenario spawns, in `phase1_route` the pilot placement's ship — tested on both.

## 9. Determinism and arithmetic

### 9.1 Rounding rows added to F4's table

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F8-1 | DataCore `f32` → µm, µm/s, ppm, µdeg; clip durations → ticks (a door's by §3.2's rule: the binary32 composed rate, then the exact ceiling) | prep | half away from the exact value; durations up | §3.4 |
| F8-2 | walkability `n̂ · ẑ_m ≥ cos(maxClimbAngle)`, `ẑ_m` the walker frame's +Z carried into the member at full binary64 precision from the links' canonical quaternions (§4.6; never the ppm capsule axis, finding r33-2) | per query, from the triangle's own normal (no stored table, finding r13-9); the same comparison at selection, revalidation and restore | binary64 under the tolerance contract (§9.3) | — |
| F8-3 | facing → `(cos ψ, sin ψ)` ppm; yaw quaternion `(0, 0, sin ψ/2, cos ψ/2) · 2³⁰` | per facing change | half away; F4 row 8's canonical sign | unit scale |
| F8-4 | direction normalisation; `v_des` | stage 3 | `isqrt` up; truncate | `|v_des| ≤ s (1 + 10⁻⁶)`, `s ≤ 15` m/s (§3.4, §4.2) |
| F8-5 | inertia step `(v_des − u) · k_i ÷ (6 · 10⁷)` | stage 3, grounded | half away | `|v_des − u| ≤ 2⁴¹`, `k_i ≤ 6 · 10⁷`: product < 2⁶⁸ |
| F8-6 | `v_j = 60 · ⌊√(2 |g_z| h)⌋` | at a jump | floor | `|g_z| ≤ 2³¹`, `h ≤ 10⁶` µm: radicand < 2⁵², `v_j < 2³³` |
| F8-7 | a point, displacement or direction carried across a link for a query; a support's transport (start and end poses) | per query | F4 row 9 | F4's link bounds; refusal: no move (§4.4) |
| F8-8 | hit normal → ppm | per hit | half away | unit scale |
| F8-9 | a sweep's integer split: the walker's move `⌊t' · d_i⌋` in the transport and in Phase A (§4.5; findings r11-5, r26) | stage 3 | toward zero; the walker's two parts non-collinear by less than `2√3` s-units in length, counted in the path bound (§4.5, r22-3); carriages are never split — each is at its row's offsets, its swept volume between them | `|move| ≤ |d_i| < 2³⁴` |
| F8-10 | the bounded problem of Phase A's responses, for the displacement and the velocity (§4.5, round 26): every touching and hit constraint `−x · n̂_j ≤ a_j` frozen (static geometry, quasi-static ships, the support's carriage, and every other carriage's swept volume), computed binary64 normals, the support-plane equality under the grounded law, and (for the velocity) the per-axis ±6 · 10⁹ limits (findings r11-4, r12-5, r13-1, r13-4, r13-5, r15-4, r26) | stage 3 | the first of the eight per-axis floor/ceiling roundings of the proposal, ranked by distance to the demand, that passes `F` (the member-frame lattice check through F4's integer carry with the contact predicate `−dot(carry_j(x′), n_j) ≤ a_j`, every original constraint, the six limit faces, the support-plane equality within its lattice tolerance, the non-lengthening bound `x′ · x′ ≤ (⌈|x|⌉ + 66)²` (r34-a1); zero normal progress allowed; opposing pairs within 3 s-units, away from the nearer); then the other candidates of the working set in their order; then the outward fallback along one direction; else `x′ = 0`, which always passes (r20-1, r21-1, r21-2, r21-5) | `|x| < 2³⁴` (the three-axis motor displacement, 1.04 · 10¹⁰ s-units, §9.2), exact in binary64 |
| F8-11 | the feet at the support height `z* = max(bottom, min(c_z, z_p))` | stage 3 | `c_z` and `z_p` each to the nearest s-unit, half away | within the probe span and `c_z ≤ top + 2 r_g` (a start contact lies within the start sphere, finding r12-2): `≤ 2g + 1 mm + |f₁_z − f_s_z| + 2 r_g` |
| F8-12 | facing from a direction, `atan2` → µdeg: the carried forward vector at a relocation, the canonical `UC_CREATE` quaternion's yaw at a create (§7.1), the exit rotation's forward axis at prep (§8; a vertical one refused, finding r20-6) | at a relocation, a create and prep | half away, mod 360° | — |
| F8-13 | Lift offset `s(j)` and arrival tick `N` (WP-P5 §10) | Per moving lift per tick | Portable binary64 `log1p` and `expm1`, floor to s-units, exact cruise step `60v`, clamp to the exact stop at `N = ⌈60T⌉` | Path ≤ 64 m and at most eight nodes, no per-tick integration or stored ramp accumulator |
| F8-14 | reserved (Part B: ladder rates) | | | |
| F8-15 | reserved (Part B: transitions) | | | |
| F8-16 | reserved (Part B: samples) | | | |
| F8-17 | the lift's ground contact: the carriage box cast's fraction → the contact travel `c = ⌊t · L_a⌋` → `to_offset` (the box given by its integer `lo`, `hi`, §6.3; the box cast's own contract (i)–(iv), exact integer arithmetic in the ship's frame on triangles carried by F8-7 (`I384`), a flush start a start overlap, a hit counted only with `n̂ · d̂ ≤ −0.1` decided exactly, findings r35-a4, r36-a6, r39-a1) | at a departure whose leg is at least 10 mm and descends in the parent frame | `c = ⌊gap · L_a ÷ speed⌋` exact, toward the start; then no contact when `c ≥ L_a − 360,000` s-units (the runtime's 0.1 mm, before any backoff, r36-a6); else the 1 mm skin, `max(0, c − 3,600,000)` | within the leg, and a shortened leg more than 1.1 mm short of its stop |
| F8-18 | reserved (Part B: ladder dismount composition) | | | |
| F8-19 | (removed in round 8: the certified entry; the tolerance contract reports binary64 roots, §4.5) | | | |
| F8-20 | the grounded tangent velocity's rise along the support plane `ρ = −(n̂_x u_x + n̂_y u_y) ÷ n̂_z`, stored in `vel` (§4.3 step 1; findings r12-4, r13-2) | stage 3, grounded | binary64, rounded up (away from the plane); then a tangent velocity over the limits is fitted along the slope — the exact scaled point `φ · u_xy` (`φ` the exact rational of §4.3), then the first of its four horizontal neighbours, ranked by distance (x before y, floor before ceiling), whose recomputed `ρ` and tangent fit all three limits, else the truncation of a 5 v-unit-margin `φ` (r24-4, r25-6) | `n̂_z ≥ cos 70°`; `|d|` per axis `≤ 6 · 10⁹` after saturation |
| F8-21 | the step-up's second settle: the advance's first entry into the blocking tread's footprints → the entry feet (§4.3; finding r21-6) | stage 3, a step-up | footprint vertices by F4's integer carry (F8-7); each crossing's parameter `num ÷ den` exact; the least chosen, and exact ties found, by the quotient-and-remainder comparison (never cross-multiplied; finding r22-2), ties then by triangle key; the feet `start + t_e · Δ_xy` per axis to the nearest s-unit, half away from zero | rebased on the path's start, footprint coordinates `< 2⁵⁰` s-units (§4.4) and `|Δ_xy| < 2³⁴`: the crossing's `num` `< 2¹⁰¹` and `den = Δ × e < 2⁸⁵`; only `0 ≤ num ≤ den` is a crossing; the comparison's operands never exceed the originals (`num₁ · den₂` would reach `2¹⁷⁰`); `num · Δ_k < 2¹¹⁹`; all in `i128` |

### 9.2 Bounds and overflow policy

Every operand is bounded by admission (§3.4), by state invariants, or by saturation, and no product leaves `i128`:
- **Walker velocity**: within ±100 m/s (6 · 10⁹ v-units) per axis at every update (§4.3): saturated per axis under the
  airborne law and at a takeoff, fitted along the slope (the support-relative horizontal speed reduced) for a grounded
  tangent velocity (finding r24-4); `Create` denies,
  restore refuses and a relocation is refused beyond it (§5.2). A long fall reaches the bound and stays (a numeric
  terminal speed, Declared; no drag in the data; `c2_hangar`'s 111.8 m drop reaches 46.8 m/s).
- **Positions**: a walker within ±2²² mm of its frame's origin (checked at `Create`, `Place`, relocation and restore;
  the motor holds it there by the bound's six faces in every contact set, §4.4 item 4 — a move toward the bound meets
  its face and slides along it as along a wall, 1 mm short by F8-9's backoff, and a tick whose sweep the bound stops is
  counted with the carry refusals, once a walker; note i37, replacing round 4's cut and clamp); geometry within its
  section's extent (§3.4).
- **Per-tick quantities**:

  | Quantity per tick | Bound | From |
  |---|---|---|
  | motor displacement `d = vel` | `≤ 1.67` m per axis, **`|d| ≤ 2.887` m** in length (all three axes at ±100 m/s, as `UC_CREATE` admits; finding r11-6) | velocity saturation |
  | collide-and-slide moves | the transport `≤ |v_sup|` (at most 166.7 mm per axis) and the walker's own ordinary slide segments `≤ |d₀| + 280` s-units in length (no pushes, no budget: frozen constraints never lengthen it beyond the roundings, the fallback's steps and the splits; findings r22-3, r26); a committed step-up's legs bounded each by itself, not by that path bound — the rise `≤ g_s`, the advance `≤ |d₀|`, each settle's adjustment within the adjustment row below (finding r27-5); `|d₀| = |vel − v_sup| < 3.18` m under the grounded law (each axis at most 1.67 m plus a support step of 0.17 m), `|vel| ≤ 2.887` m under the airborne law | F8-9, §4.5 |
  | a query's swept box (locality, §4.4; finding r10-8) | walker-shaped queries `< 10.1` m across (`e_q < 2¹³` mm); the lift's path and box cast `e_q < 2¹⁹` mm; rebased offsets `< 2²⁷` mm | §3.4, §4.4 |
  | vertical adjustment of the feet | `≤ 2g + 1 mm + |f₁_z − f_s_z| + 2 r_g < 6.7 m` (a start contact can lie up to `2 r_g` above the probe's top, finding r12-2) | §4.6; `g ≤ 1.2` m, `r_g ≤ 0.5` m, `|f₁_z − f_s_z| < 3.3` m (the moves and a support transport) |
  | ground probe span (finding r9-7) | `≤ 2g + 1 mm + |f₁_z − f_s_z| < 5.7` m | §4.6, `g ≤ 1.2` m, the moves above |
  | lift box cast (the ground contact) | `≤` the leg, 64 m (the C2's measured 5.966 m) | §3.4, §6.3 |
  | carriage step | `≤ MaxSpeed ÷ 60 ≤ 166.7` mm | §3.4, §6.3 |
  | support transport (its stored `support_vel`) | `≤ 600,000,000` s-units (`V_sup ÷ 60`, 166.67 mm) per axis, else not a support (finding r11-6) | §4.6 |
  | relocation velocity | `≤ 100` m/s per axis, else refused | §5.2 |
  | feet change in one tick, all causes | `< 10` m | the sum above |

  So every state the motor writes passes restore's checks, autonomous changes (sensors, lift phases, crossings, ground
  contact) included.
- **Locality before narrowing** (finding r5-9): every query's per-member test is exact `i128` before any subtraction is
  narrowed to `i64` or binary64 (§4.4), so a member far from the walker is skipped wherever in F4's range its frame lies.
- **Timers**: elapsed comparisons only (§6.4).
- **Divisors**, each with an admitted or structural lower bound: the closest approach's `e · e` (a ray with no motion
  across the axis has none: no hit unless already in contact, decided by the start contact); `6 · 10⁷` and `10¹²`
  (constants); `⌈√(f² + r²)⌉` only when `f² + r² > 10¹²`; the lift's `v ≥ 0.5` m/s and positive segment lengths
  on nonzero legs (§6.3); the skin's `|d_i| > 0` (a zero displacement is not swept, §4.5); clip
  durations' frame rate > 0 (the writer refuses a non-positive one) and the doors' effective speed > 0 (a
  non-positive or unknown `DoorAnimationSpeed` is 1, §3.2); face normals' `|n| > 0` (degenerate
  triangles dropped); `n̂ · ẑ > 10⁻³` for a crossing and `z_p` (§4.6).
- **Gravity**: F5's ≤ 2³¹ µm/s² after rotation.
- **Tests** at every bound of §3.4 and here, on both targets: each admitted bound and the first refusal beyond it (§10
  PR 1), a walker at ±100 m/s in a corner, **a `UC_CREATE` at (100, 100, 100) m/s** (admitted; its first sweep's `|d| = 2.887` m within §9.2's three-dimensional bounds, and with a support's transport the moves, probe span and adjustment within theirs; finding r11-6), a walker at ±2²² mm, the longest admitted lift leg, a 1 m jump at
  2³¹ µm/s².

### 9.3 Floating point: the tolerance contract

Everything that enters state is exact integer, F4's quantised arithmetic, or these `f64` paths, each quantised once:
the narrow phase and distances (binary64 from rebased integers; `libm::sqrt`); the walkability and crossing tests;
`cos`/`sin` of the facing and `atan2`. The canonical build's no-FMA contract **and the canonical floating-point mode**
make every one bit-identical on both targets (finding r32-6): the rounding mode is part of the result — `(1 + 2⁻²³)(1 −
2⁻²³)` is 1 under nearest-even and `1 − 2⁻²⁴` toward zero, 60 against 61 ticks for §3.2's door. **PR 2 relies on the
merged floating-point-mode contract** of PR #105 (`0616667`; `docs/04-persistent-universe.md` §3, "The floating-point
mode"; finding r36-a7), and claims nothing beyond it: every call **requires** the default mode (MXCSR's control bits at
`UC_MXCSR_DEFAULT`, `0x1F80`: exceptions masked, round to nearest-even, FTZ and DAZ off) — on Windows the caller's
obligation under the x64 convention, on Linux a ucsim precondition; the library never writes MXCSR; every entry point
**but `uc_get_api`** (the exempt bootstrap) reads it and refuses a call made in another mode with `UC_BAD_FP_MODE`
before touching anything — **best-effort detection** of a caller that broke the contract, not a guarantee; the game
**establishes** the mode for each call through `UCSim::Call`, which holds a `UCSim::FScopedCanonicalFpMode`
(`game/Source/UnrealCitizen/Public/Sim/UCSimFpMode.h`), and Rust-spawned workers start in the platform default (debug
builds assert it). F8 adds no entry point outside that check and no path of its own around it. The prep writer's
binary32 products (§3.2) are nearest-even, the writer's process checked the same way. **No binary64 decision is claimed exact**: each is taken under §4.5's tolerance contract — an evaluation error
below `E = 10⁻⁵` mm proved from §3.4's extents and speeds, and every decision made with a margin (`δ_h = 10⁻³` mm for
contact, `τ = 1` mm for landing, the 0.5 mm touching band, 10⁻⁹ rad for walkability, 10⁻³ for a plane facing up), so a
case within the error of a boundary may go either way and no test pins it (round 8: the `I512` predicates, uncertain
bands, certified entries and interval-end certification of rounds 4–7 are removed). Exact integer arithmetic remains
where it is cheap and its widths are obvious: locality, AABBs, sensor boxes, the lift path and door origins (`i128`),
**the lift's ground-contact box cast** (`I384`, §6.3, finding r39-a1: once per departure, so exactness costs nothing
that matters),
timers, lattice positions and the rounding rows.

Grouping the probe's contacts (10⁻⁶ in `t`, 1 µm in `c`) is binary64 by design: deterministic on both targets, with no
boundary claimed.

**Witnesses** (`scripts/check_determinism.ps1`, a `walk` line each): 1,000 seeded casts (fractions and normals as
bits); a 10-minute C2 walk (state hash every 600 ticks); a jump; a jump from a rising carriage; a stair climb; a ramp
crossing; a 45° slope walk; a lift ride with the ground contact; a frame switch both ways on a rolled ship; a BVH build
digest per section; the wall-interior cast.

## 10. Tests and exit checks (Part A)

Each test sits in the PR that first makes its promise.

### PR 1 — data
- The archive test (§3.5) on LIVE `4.10.201.48085`, every value it names printed.
- Codec round trips; refusal at each admission bound with the field named (the ladder's empty climb interval, illegal
  mount heights, `animationTravelDistance` 0, a played clip at speed 0, a radius below 10 mm, `airControl` or
  `airResistance` ≠ 0, a spherical environment grid, an aperture bound to two lifts, an aperture in two roles of one
  lift — gate and gateway, gate and landing door, landing door and gateway — named by lift, stop and aperture
  (finding r7-12), a spread below 125 mm, an `interior` position — a sensor corner, a stop, a door origin, a ladder
  or exit end — one millimetre beyond its section's extent (±2¹⁸ or ±2²⁵ mm), accepted at it (findings r7-13, r9-13); a
  gear or other aperture bound to a lift or a sensor; **a lift with `EasingDistance` 0** refused by name before any
  division, and one at the least value the acceleration bound admits for its `MaxSpeed` accepted (finding r29-k7)); **at bundle merge and session admission, the cross-section checks**
  (finding r12-7): an `interior` whose aperture count differs from its contact section's, an object or pose ordinal
  out of range, carriage objects shared by two lifts, and **an otherwise valid bundle whose open gate protrudes beyond
  the stored carriage AABB** (the AABB written over the rest endpoints only) — each refused by `sim-pack-merge` and by
  session admission naming the section, the lift and the axis, while `Section::validate` alone accepts each; **the owner kind
  and seats** (finding r13-8), each at both `sim-pack-merge` and session admission: a paired fixture — an `interior` with a
  door origin at 300,000 mm, accepted for an environment owner and refused for a vehicle owner; an `interior` whose
  declared `owner` is a vehicle while its id resolves to an environment section (and the reverse), refused; an
  environment `interior` carrying a lift, a sensor, a ladder or a seat, refused; a seat row naming a `Frame` pose
  (in range, not a `Seat`), and two seat rows naming one `Seat` pose, each refused; **a `Seat` pose with no seat row,
  and two `Seat` poses sharing an id, each refused** (finding r14-2); **the Golem's entry door's role is `door`** on the
  real Golem aperture (finding r14-1, through the archive test's role sweep); **the door predicate's two branches**
  (finding r15-6): a fixture with a single-procedural door record whose transition tag alone is on the fragment (no
  close tag anywhere) — `door`, both clip timings from the reversible transition clip; a fixture whose rig has a valid
  door record that does not match the fragment, while the fragment carries `Open` and a same-fragment clip `Close` —
  `door` by the generic branch; and the gear aperture still `gear` when its clips also carry `Open`; **the joint
  stage** (finding r16-6): a correctly tagged clip whose `AttachmentJoint` exists on no bound rig — `other`, as the
  runtime makes no door; one with no procedurals whose binding tracks' bones exist on the rig — `door`; and a clip
  binding two rigs of which only one has the matching door record, both with the joint — the data predicate holding
  across the rigs and the aperture `door`, as the runtime; **timing over several rigs** (finding r22-6; **the effective speed**, finding r29-k6: a
  door record with an unknown speed, with speed 0 and with speed −1 — each timed at speed 1, as the runtime plays it, never
  refused; two qualifying rigs at speeds 0 and 1 — agreeing after the fallback, accepted; **the playback time**, finding
  r30-6, each against an independent computation of the runtime's playback: a clip keyed at frames 0–30 at 30 fps
  with rig speed 1 at **the four signed composed rates** (finding r33-7) — **+1 and −1 each 60 ticks, +0.5 and −0.5
  each 120 ticks** (the key-count reading gave 62 at 0.5) — each rate both as a single-procedural door's open and as
  its reversed close, which takes the same ticks; and for each rate and each direction its endpoints asserted on the
  doorway fixture of the signed endpoints below: at +1 and +0.5 the open endpoint baked from frame 30 and the closed
  one from frame 0, at −1 and −0.5 the open endpoint from frame 0 and the closed one from frame 30, the capsule passing
  at the open endpoint and blocked at the closed one in each case; a composed rate of 0 refused by name; **the signed endpoints** (finding r32-2): a door whose clip has the doorway clear at
  frame 0 and the leaf across it at frame 30, at composed rate −1 — its open endpoint baked from frame 0 and its closed
  one from frame 30, a capsule swept through the doorway passing at the open endpoint and blocked at the closed one; the
  same clip at rate +1 — the reverse; and a single-procedural close reversed from either; **complete outcomes on one
  rig** (findings r32-3, r33-4), on one doorway rig with two leaves, each test **in both catalog orders** with the same
  result and message: **a competing pair**, two playable options for the fragment and tag sharing a scope and lasting
  30 and 60 ticks, is two outcomes and is refused by name (the rig, and each outcome's option with its completion
  tick); **a disjoint-scope pair**, one option per leaf in scopes `A` and `B` lasting 30 and 60 ticks, is one outcome
  and is accepted with `open_ticks` 60 and an open endpoint with both leaves open (in PR 2 the doorway blocks at
  `since + 59` and is clear at `since + 60`; the closed endpoint has both leaves closed); that pair plus a third option
  with an empty scope list, which competes with both, is refused (two outcomes, `{A, B}` and the third); two options
  in disjoint scopes driving a common channel of the leaves' bones are refused, naming both; a clip in the outcome
  driving only a bone that poses none of the aperture's objects, longer than both leaves, leaves the completion tick
  at 60; two competing options that agree on endpoint and completion tick are accepted, with one value; **the binary32 rate** (finding r31-5): rig speed `1 + 2⁻²³` and fragment
  speed `1 − 2⁻²³`, their binary32 product exactly 1, frames 0–30 at 30 fps — 60 ticks (the exact rational product
  would give 61), beside the reversed clip): a one-second
  clip binding two qualifying rigs at `DoorAnimationSpeed` 1 and 2 (60 and 30 ticks) — refused by name, the aperture
  and both rigs with their ticks, **with the rigs enumerated in both orders** and the same message; the same at 1 and 1
  — accepted, one duration; a second rig without the driven joint (not qualifying) at speed 2 — ignored, accepted; the
  archive test lists every multi-rig aperture of the C2, the Golem, the Gladius and the scenario hangars with its
  agreeing ticks (a mismatch in a real pack is reported before PR 1 merges); **multi-rig origins** (finding r23-4): on a
  synthetic vehicle with a lift, a door clip binding two qualifying rigs at equal speed, one rig's origin inside a
  leg's path box and the other's outside it, on opposite sides of the box's boundary — refused by name (the aperture,
  both rigs and their origins), **with the rigs enumerated in both orders** and the same message; the two rigs at the
  same origin — accepted, that origin stored; the differing pair on a vehicle without a lift — accepted, the least rig
  id's origin stored; the archive test lists every multi-rig door of the C2 and the Golem with its rigs' origins (a
  difference on the C2, which has a lift, is reported before PR 1 merges); **carriage-owned sensors and carried
  doors** (finding r22-5): a synthetic lift whose carriage carries a proximity sensor opening a free door — refused by
  the writer naming the sensor, the lift and the door; one whose carriage carries a free door (not its gate) — refused
  by the writer and, with the writer's check bypassed, by merge and admission, naming the aperture and the lift; a
  sensor beside the shaft but not carriage-owned, opening a free door — accepted, and in PR 2 a walker in its box opens
  the door with the carriage at the rest stop and displaced at another stop alike, while a rider on the carriage at
  the box's position displaced by the carriage's travel does not (the box fixed in the ship frame; the vacated and the
  displaced positions both asserted); the C2 and the Golem accepted (no
  carriage-owned sensor, no carried door but the C2's gate); **door links** (findings r33-5, r35-a9), split by where the
  evidence exists. **At the writer only**, which sees the package's ports and rigs: a target rig qualifying for two
  apertures refused by name; a target port whose item is no `door` aperture (none, `gear` or `other`) dropped and
  listed; a toggle source skipped and listed. **At the writer, `sim-pack-merge` and session admission**, on encoded
  sections that differ in what they carry: a source or target ordinal at the aperture count; a target whose stored
  role is `gear` or `other`; a target that is a gate, landing door or gateway of a lift; a source bound to a sensor; a
  cycle of two links; a chain of 9 links (8 accepted); a link in an environment's `interior`; `on` or `verb` out of
  range — each refused by name; **inert lift doors** (finding r34-k4): a lift gate of two clips with no rig-playable `Close` refused
  by name at the writer, merge and admission, and a sensor bound to a door without both `playable` bits likewise;
  **root-owned tags** (finding r34-k10): a root-owned door whose `Open` and `Close` are in the fragments' `tags` only —
  an aperture of role `door`, as `CollectDoors` makes one; **authored locks** (finding r34-k9): `initial_locked` read
  from an instance override and from the class, and 0 without a record; **two qualifying rigs with opposite locks**
  (findings r35-a7, r35-k3) refused by name, the aperture and both rigs with their locks, the same message with the
  rigs enumerated in both orders, and equal locks accepted; **playback bounds** (finding r35-a8): a 60-tick leaf
  beside a 7,200-tick non-posing clip accepted (`open_play_ticks` 7,200) and beside a 7,201-tick one refused, at the writer
  and by `Section::validate` at encode and decode (a hand-encoded `open_play_ticks` of 7,201, and one below its
  completion tick, each refused); **call sources** (finding r35-a6): two interactions of one panel entity requesting
  one stop with different gateway verbs — two sources, ordered by interaction, each with its own verbs; a
  hand-encoded pair out of (entity, interaction) order, or repeated, refused at decode; **many scopes** (finding r34-a4): a rig with
  32 disjoint scope pairs, each pair two alternatives — accepted in time linear in the options when every pair
  agrees, refused naming the one disagreeing component when one does, and a 17-option component refused by name; the
  archive report printing per component, never per outcome; an environment `interior` carrying a link refused; a ship
  without `interior`, a walker without `actor` and an environment without its `interior` refused; an older bundle
  refused.
- **Played clip durations** (finding r36-a5), each through extraction (the exporter's sidecar, then the writer) and
  through playback (`FSCPlayerClip::Parse` and the runtime's `ActionClock × Speed ≥ Duration`, an independent
  re-implementation accumulating a binary32 clock by `float(1/60)` a frame): a **sparse** clip with two keys at frames
  0 and 30 at 30 fps — `D` = 1 s, **F8's 60 ticks at speed 1 and 120 at 0.5, the runtime re-implementation's frames
  61 and 121**, both pinned and the one-tick difference asserted as §12 declares it (finding r37-a2; the key count
  would give 4); a clip whose position keys end at frame 30 and rotation keys at
  frame 45 — 90 ticks; a clip whose sidecar has no positive `duration` — `frame_count ÷ fps`, as the runtime's
  fallback; a binary32 `D` whose exact rational times 60 is an integer and one just above it, each at the exact
  ceiling. **A seat's exit** on a synthetic seat: a Deselect body clip of 30 ticks, a Deploy whose rigs play 90 ticks
  and an Exit clip of 45 — `deselect_ticks` 30, `deploy_ticks` 90 by the rigs' playback rule (not the Deploy body clip's
  length, which differs), `exit_ticks` 45; the real C2 and Golem seats printed by the archive test with all six
  values and the clips each came from.
- **What one aperture row can represent** (round 38), each refused by name at the writer with the same message in both
  enumeration orders: **unequal tracks** (finding r38-a1) — a single-procedural door whose 90-frame transition clip has
  a leaf track ending at frame 60 and a constant track to frame 90, refused (the clip and the track named); the same
  clip as a shared `Open`/`Close` clip opened at `−1` and closed at `+1` (finding r41-a2: opened 30 ticks, its forward
  close would resume at frame 30 and take 60 ticks where F8's credit gives 30), refused likewise; the same
  clip with both tracks to frame 90, accepted; **one clip at two rates** (finding r38-a2) — two disjoint-scope options of
  one outcome starting the same non-posing clip on one rig at rates giving 60 and 30 ticks, beside a 20-tick posing
  clip, refused in both draw orders; the same at equal rates, accepted with playback ticks 60; **one authored start**
  (finding r38-a3) — two qualifying rigs whose records author one open and one closed, refused (the aperture and both
  rigs); a door without a record whose bind pose differs from its closed endpoint by 5 mm, accepted, its deviation
  printed, and in PR 2 its collision at tick 0 the closed endpoint's (the Declared start); the archive test prints the
  three checks for the C2, the Golem, the Gladius and the scenario hangars. **One effective playback per reversible call**
  (finding r39-a2): a single-procedural door with two competing transition clips that agree on endpoints, ticks and
  track ends but reach half travel at frames 30 and 45, refused (each outcome's options named), in both catalog
  orders; one clip, accepted; **a shared `Open`/`Close` clip in all four sign pairs** (finding r40-a2), each
  through extraction, a `UC_DOOR_ORDER` close's receipt and a capsule swept through the doorway: open `+1` / close `−1`
  and open `−1` / close `+1` — reversible, the close `APPLIED` and the doorway blocked after its stroke (with equal
  magnitudes the reversal credit the exact playhead; at `+1` / `−0.5` the proportional reading); `+1` / `+1` and `−1` /
  `−1` — inert, the close `DENIED` and the doorway still clear. **Independent strokes on a shared rig** (finding r40-a5): two `door`
  apertures of one rig on a lift-free synthetic vehicle, distinct bones and fragments, in one scope — refused by name;
  in disjoint scopes — accepted, and in PR 2 B opened half-way through A's stroke leaves A's settling tick unchanged. **A shared
  channel** (finding r41-a1): the same two apertures in disjoint scopes whose clips both drive one latch bone's rotation
  — refused by name (the rig, both apertures, the channel); with independent channels — accepted. **The inert close's
  timing** (finding r41-a3): a 60-frame shared clip at 60 fps opened at `−1` and ordered closed at `−2` after 30 ticks —
  the close `DENIED`, F8's door at the open end on tick 60, the runtime re-implementation's on tick 45, both pinned and
  the difference asserted as §12 declares it; at `−1` and `−1`, both on tick 60.
  **Door ticks against the frame advance** (finding r40-a6): `LastFrame` 12, 25 fps, composed rate `0.9f` — F8's 33
  ticks and the runtime re-implementation's (a binary32 `DeltaSeconds × Fps × Speed` added to a double playhead at
  `float(1/60)`) 32, both pinned and the difference asserted as §12 declares it; the lift oracle reads F8's.
- **The amended F10 contracts** (finding r6-1): a record without a world and with a bundle accepted, one without a
  bundle refused; an environment input of `environment` + `interior` accepted, one with either missing or an extra
  section refused; session admission accepts an `interior` keyed to an environment id and refuses one keyed to
  nothing, and a bundle where a vehicle and an environment share an id.
- `environment_frames` gives `c2_hangar`'s hangar frame its grid; a world-frame grid and an `interior` grid that differ
  refuse the bundle. **Lossless grid boxes** (finding r10-5): a box with an **odd-millimetre width** (min 0, max
  1,001,000 µm) and one with a **sub-millimetre boundary** (min 250 µm, max 3,000,750 µm), each written into a world
  section and the `interior` section from one extraction: the bundle is admitted (the two equal), and the worldless
  and world-bound sessions' `GridRule`s are identical and classify the same points inside and outside (each boundary
  and one s-unit beyond it, per axis); each changed by one micrometre in either section refuses the bundle.
- **Every reader of the record and bundle** (finding r7-1; §3.5's list): the game's `FUCPrepared::Problem` accepts a
  worldless record with a bundle whose inputs are environments, vehicles and the actor digest in order, and refuses one
  without the actor digest, with the world digest where there is no world, or out of order; `scenario-verify` passes a
  worldless record with no placements (no world-section dereference) and refuses placements without a world;
  `sim-pack-merge`'s `check_bundle` admits the worldless bundle.
- **The production path**: normal prep of `c2_hangar`, `golem_showcase` and `phase1_route`; then on **the same
  recorded bundle** the game's shallow check, the deep check, `scenario-verify`, and an offline session opened on that
  exact artifact; digests equal on both targets.
- **Fixtures and digests migrate with admission** (findings r8-15, r9-9). PR 1 is where `interior` becomes required, so
  PR 1 migrates **every built-in bundle** opened under the rules' requirements (`ucsim/src/toy.rs:75`): the toy, the
  world toy and **F6's route fixture** (`route_encoded()`, WP-F6 §12: three ship assets and two bound environments).
  Each of their **five owners** — every vehicle and every environment section — gains its `interior` section: empty
  lists and every aperture a `door` with zero clip ticks, so nothing a case can see changes; a vehicle's grid absent; a
  bound environment's grid **equal to its world frame's grid** (§3.4 refuses a differing one), an unbound one absent.
  PR 1 updates every corpus input that pins one of their digests — the world toy's (`uc-conformance/corpus/log.json:17`)
  and every `route_digest()` input of F6's `quantum-*` cases — and then runs **the existing corpus, F6's cases included,
  through normal admission against F6's frozen witnesses** under both flight models: every case equal byte for byte,
  the only classified changes those digests (the gate asserts each new fixture is the old plus its `interior` sections
  only). The encoding-5 projection and the walker cases stay in PR 2.
- **No hand-built bundle or record left behind** (finding r10-12 and the round-10 sweep). The ordered inputs of a
  bundle (`[world] + environments + vehicles + actor`) are produced by **one Rust function**,
  `scenario_verify::bundle_inputs(record)` (used by `scenario-verify`'s order check and by every Rust test that
  re-merges a record's bundle), and in Unreal by the rule the writer and `FUCPrepared::Problem` share; a fixture never
  lists inputs itself. PR 1 migrates every test that
  assembles a bundle or a prepared record which a changed reader or the rules' requirements read:
  - **the terrain identity test** (`crates/scviewer-core/tests/terrain_mesh.rs:80`): inputs from `bundle_inputs`, the
    changed vehicle chosen by its `vehicles[]` index (not "the last input", which is now the actor), and its witness
    tightened: the re-merged bundle differs from the recorded one **in that vehicle section only** (every other section,
    the `actor` and `interior` sections included, byte-equal), and the glb is unchanged;
  - **the Unreal scenario-test builder** (`UCScenarioTests.cpp:106`): a bundle for every record, worldless ones
    included, its inputs `[world] + environments + vehicles + actor` with the `actor { pack, pack_digest }` entry;
  - `scenario_verify_tests.rs` (its hand-merged records at `:74`, `:129`, `:203`, `:266`), with the actor and
    `interior` inputs;
  - found by the round-10 sweep, two that assume "a bundle exactly when a world": the deep refusals'
    world-rename case (`SCPrepareDeepTests.cpp:365`, which dereferences `Record.World` under `if (Record.Bundle)` —
    guarded on the world from PR 1, since every record now has a bundle) and its vehicle-change case (`:536`, whose
    input index `1 + Environments + Changed` becomes the world-aware offset); and the record round trip
    (`UCScenarioTests.cpp:862`, `Inputs.Num() == 1 + 3 + 2`, now with the actor input).
  Tests that only exercise a codec, the contact comparison or `bundle_frames` (`uc-conformance/src/gate.rs:1722`,
  `scviewer-core/tests/flight_match.rs:28`, `uc-rules`' world-frame tests) build no admitted session and are listed in
  the PR as audited. PR 1 runs, beside the three Rust built-in bundles: the existing terrain **deep-refusal** case
  (`UnrealCitizen.Prepare.DeepRefusals` on the regenerated `out/f10pr2/vehicle-change` packs) and **the worldless
  prepared-record tests** in Unreal and Rust.
- **Admission bounds** (§3.4): each motion-relevant bound at its admitted value (accepted) and one unit beyond
  (refused, naming the section, field, value and bound); the extents at their admitted endpoints and the first
  representable value beyond (finding r9-13): a vehicle point at ±2¹⁸ mm accepted and at 2¹⁸ + 1 mm refused, an
  environment point at ±2²⁵ mm accepted and at 2²⁵ + 1 mm refused (both representable in the `i32` mm wire); the
  triangle counts at 2²⁰ and 2²⁴ and one more; the cross-section rule's lift clause (implied by `V_sup`, §3.4: the
  fastest admitted lift, 10 m/s, passes with the Player) and its `V_sup` clause below; the slope rule at equality and one µdeg steeper; **the leg-gap ranges** (finding r19-7): a 175 mm leg
  gap accepted by the codec (and 174.999 mm refused there), then in an otherwise admissible bundle 333,333 µm refused by
  the cross-section rule (named in the refusal) and 333,334 µm accepted; **the stance clearance rule** (finding r10-3) at
  equality and one µdeg steeper, and review r10's actor (r 800 mm, g 400 mm, 60°) refused naming the stance;
  **the complete recorded `phase1_route` bundle**, Green Glade's exterior included, admitted and opened as a session
  (finding r9-1), its per-section triangle counts equal to §3.4's table and its forest bound `20 N + 32 T` computed
  from them (the index itself is PR 2's `broad.rs`, so its measured build is PR 2's gate, finding r10-9); the archive
  test's printed extents, counts and timings for the C2, Golem (its grid gravity included, §4.8), Gladius and the
  scenarios' hangars, each within its bound.

### PR 2 — the motor, doors and lifts (`UC_CAP_WALK`; synthetic packs in `uc-pack`'s fixtures; real packs in ignored tests)
- **Speeds** (finding r6-14, narrowed by §3.4). Each gait and direction reaches `v_des` exactly and within three ticks
  to 1 % at the Player's 50/s: forward sprint 432,000,000 v-units, strafe at RunFast 251,100,000, crouched forward
  RunFast 138,000,000; stopping likewise; at the admitted 25/s and 60/s the closed form `(1 − k_i/60)ⁿ` within the
  rounding; `|v_des|` at 45° and 15 m/s within `s (1 + 10⁻⁶)`. **The gait conversion** (finding r29-k8): a gait of
  7,200,001 µm/s — `s` = 432,000,060 v-units exactly. **The inertia step's rounding** (finding r29-k4): 25/s and 60/s
  as the endpoints (at 60/s an integer gap's step is the gap itself; at 25/s, `5/12` of it); **signed half ties at
  30/s** (the step half the gap): from rest toward `v_des` = 3 and −3 v-units, steps ±1.5 → ±2; **signed 0.4 and 0.6 at
  36/s** (the step `0.6 ×` the gap; finding r31-6): accelerating from 0 toward 4 (2.4 → 2), braking from 5 toward 4
  (−0.6 → −1), reversing from 3 toward −1 (−2.4 → −2) and from −3 toward 1 (2.4 → 2), and the gap ±1 (±0.6 → ±1) — each
  step rounded half away from zero, asserted against an independent computation, on both targets.
- **Support transport** (findings r7-5, r7-10, r8-2). **A stationary rider through a fast ascent** at the admitted
  10 m/s (166.7 mm a tick) stays grounded on a flat deck at every tick, and **a 591 mm tread on that carriage** is still
  refused from a standing start beside it; **a rider jumping from that deck on a cruise tick**: the takeoff moves the
  carriage's step plus `v_j`, the capsule never meets the deck's underside, and the release velocity is that
  displacement; **a full rotation** of a deck at 30°/s with its point 10 m from the pivot (5.2 m/s, inside `V_sup`), the
  walker at zero input: its feet back at the fixed deck-local point within 0.1 mm; **the support limit in lattice units** (finding r11-6): a transport of exactly 600,000,000 s-units on one axis is a
  support, 600,000,001 is not (the airborne law), and 10 m/s + one µm/s per axis (600,000,060) is not; **on
  acquisition** (finding r29-k2): **a fast deck never masks a valid one** (finding r31-4) — two sibling ships' level decks
  at the same height under an airborne walker in the hangar frame, one moving horizontally at 11 m/s and one parked,
  **in both persistent-id orders**: the parked deck recorded (its key asserted), grounded, checkpointed on the landing
  tick and restored, the next tick equal to uninterrupted execution; an airborne walker landing on a deck whose transport of the committed feet is exactly
  600,000,000 s-units on one axis — recorded, grounded — and 600,000,001 — not recorded, `grounded = 0`, no support —
  each checkpointed on the landing tick and restored (the second accepted by restore, which it would have refused with
  that `support_vel`), the next tick equal to uninterrupted execution; the same through a step-up's settle, a promoted
  obstruction, a stance re-probe and a reacquisition after a relocation. **A still rider on a parked, rotated ship** (finding r17-7): a zero-input walker on the deck of a
  ship parked at yaw 60° (and at an oblique yaw, pitch and roll), seen from the ship's parent frame — support transport,
  stored `support_vel` and drift exactly zero at every tick for 3,600 ticks, on both targets. **The named inverse poses**
  (finding r18-7): on a rotating tick of the 10 m, 30°/s deck, `v_sup` from the start-pose inverse of `f₀` and the stored
  `support_vel` from the end-pose inverse of the committed feet, each equal to an independent computation, and the
  release velocity on the next airborne tick equal to that `vel`; checkpointed on that tick, restored, the next tick
  equal to uninterrupted execution.
- **Velocity law** (finding r5-7). The §4.3 witness tick by tick; **an actor with `jumpHeight = 0`** and `useJump` set, given a fresh jump sequence on a flat floor: the sequence consumed, grounded, its support and publication unchanged at every tick (finding r9-11); the sequence consumed when airborne, without
  `useJump`, at `g_z ≥ 0`; **a jump on an accelerating leg** (the takeoff moves `w_k + v_j` on a ramp tick with
  `w_k ≠ w_{k−1}`); a rider's feet on the carriage at every tick of an accelerating and a braking leg; **a grounded
  walker with live input entering zero gravity** (the airborne law: velocity kept, input ignored, no probe); a support
  destroyed, re-created and opened under the feet (an aperture) — the airborne law that tick; no jump on the tick after a
  relocation. **Endpoints** (finding r6-2): a walker on a horizontal ramp endpoint that opens into a vertical one (the
  support invalid that tick, no jump); a support on an object without open triangles survives its aperture's change; a
  walker supported on an open ramp at stage 5 whose sensor window closes it at stage 6, **checkpointed at that tick**,
  restored, and airborne the next tick. **A forged grid support** (finding r38-a4): a grounded row naming the horizontal top face of a closed `Grid` box
  (right owner, generation and endpoint, zero transport, walkable) refused at restore, beside that legal changed-endpoint
  restore; a `Deck` and a `Hull` support accepted. **Structural support transport** (finding r39-a3): a walker grounded on its
  own static environment floor with `support_vel.x` changed from 0 to 600,000,000 refused (live it would walk 27.78 mm
  backwards); a rider on its own ship's moving carriage with `support_vel` one s-unit off the lift's `disp` along the
  axis, refused, and with it equal, accepted; a walker supported by another member (the hangar floor from a ship
  frame) with an in-range transport, accepted. **A rider jumping on a lift's final moving tick** (takeoff with the arrival
  tick's displacement, finding r6-11).
- **Steps, ledges and falls.** A step of 589 mm and **590 mm** climbed and 591 mm refused (Stand), each **from both
  triangle orders of the tread's edge and from verified clear approach offsets of 50, 100 and 120 mm** (findings r4-2,
  r14-7: each start asserted clear by the oracle's start classification; the millimetre either side is well outside
  the contract's error), **from a measured touching pose** (the feet 26.83 mm short of the 591 mm tread, the body's lower
  sphere 360.001 mm from its edge: touching, not penetrated, asserted), and **at zero offset only as the declared
  penetrated start** (591 mm: the body 359 mm from the edge, below `r − 0.5 mm`, so the edge starts in the overlap set and
  the walker may pass through it, §12 — asserted as that, with the tread never a support; 590 mm: 360 mm, touching, and
  climbed); **stationary standing feet 50, 100 and 120 mm short of a 591 mm tread and at the touching pose, held for 120
  ticks each: grounded on the floor at every tick, never on the tread** (finding r5-3); **the slow approach** (finding r15-2):
  from the clear pose at 1 mm a tick toward 589, 590 and 591 mm boxes (and 590.25, 590.26 mm) — the 589, 590 and
  590.25 mm boxes stepped onto, the 590.26 and 591 mm boxes never crossed, the feet's horizontal position never over
  them; and review r15's actor (360 mm radius, 589.889 mm leg gap) at 1 mm a tick toward a 590 mm box — stepped onto,
  never crossed at floor height; **the step-up** (findings r16-1, r17-2–r17-4): review r16's walker (360 mm radius, 590 mm leg gap,
  62.5 mm probe) 100 mm short of a 590 mm box moving 120 mm a tick, for 120 ticks — on the box from the first tick
  (support identity and feet height asserted), never stopped at the edge; beside it an otherwise identical 591 mm box,
  approached the same way for 120 ticks — never climbed, the step-up rejected every tick, the feet on the floor and never
  over the box; **review r17's thin rail**: a 591 mm rail 2 mm thick with a landing 1 mm above the floor just beyond it,
  approached from 50 mm short at 120 mm a tick — never crossed (the settled landing is not the rail's tread), beside an
  otherwise identical 590 mm rail — stepped onto; **the slab** (findings r17-3, r18-3): an overhead slab at 1,800 mm ending
  at `x = −345` mm (the box face at `x = 0`), the walker from `x = −100` mm moving 120 mm — the rise stopped by the slab,
  the settle rising onto the tread, the standing capsule 365 mm clear of the slab, the walker on the box; the slab ending
  at `x = −245` mm — **the settle's upward sweep obstructed by the slab's edge** before the feet reach the tread (the
  obstruction and its contact asserted), the step-up rolled back to the backed-off pose, then the ordinary slide (finding r19-6); the commit check's refusal of a step-up end
  pose exercised separately by the forged-end fixture; **a tangent side wall** (finding r18-4): a vertical wall parallel to the
  travel, exactly tangent to the walker, beside the 590 mm box, under sustained input for 120 ticks — the step-up's legs
  tangent to it proceed, the walker on the box on the first tick, never closer to the wall than its start; **a narrow
  tread at speed** (finding r18-5): from 100 mm short of a 2 mm rail 590 mm high, at 12 m/s with 60/s inertia (200 mm a
  tick) — the second settle, over the rail's edge, puts the walker on the rail's top on that tick (support identity
  asserted), and the 591 mm companion rail under the same input is never crossed; **the three rails together** (finding
  r21-7), under that same input, side by side and pinned in one fixture: the **589 mm** rail, which the body clears by
  1 mm, crossed at the floor's height (no body hit, no step-up; the feet 98 mm beyond it, outside the probe's reach;
  the floor the support at every tick, the rail never one — the declared skip between probes), the **590 mm** rail
  stepped onto by the second settle, the **591 mm** rail never crossed; and at 120 mm a tick from the same start the
  589 mm rail stepped onto (selected by the end probe), so the skip is visible on both sides; **the Player landing at
  speed** (finding r22-4), beside the steady-gait fixtures: the Player (its own data, the 125 mm probe) airborne with
  100 m/s horizontally, landing on a level floor so that its first grounded tick (22.67 m/s after the inertia step
  toward the 7.2 m/s sprint, 377.78 mm) starts 180 mm short of a 2 mm rail — at 589 mm crossed at the floor's height
  (neither endpoint probe selects it; the floor the support at every tick, the feet at its height), at 590 mm stepped
  onto by the step-up's second settle, at 591 mm never crossed; and **a 1 mm lip** beside a level floor at RunFast —
  the lip the selected support only from a probe within 15.78 mm of its edge, asserted at ±0.1 mm of that distance;
  **the tread box and the entry on the lattice** (finding r21-6):
  review r21's approach from `(−100, 0)` mm by `(201, 96)` mm toward the 2 mm, 590 mm rail — the advance's own swept
  box asserted not to reach the rail's top (its lowest point 1,180.25 mm), the tread box reaching it, `T_b` gathered
  through the index **equal to a full scan** of every triangle of the member under the same predicate (box, walkability,
  coplanarity, connection), here and on the split rail and the oblique approach below; the entry `y = 3,200 ÷ 67` mm
  rounded to `(0, 171,940,299)` s-units, the walker committed there at `z` = 2,124,000,000 s-units (590 mm) on the
  rail's top that tick, support identity asserted, on both targets; **the entry ordering** (finding r22-2): a tread on a
  member yawed 60°, its footprint triangles' long edges with endpoints up to 201 m away per axis, entered by a
  223 mm advance at two crossings whose cross-multiplied comparison needs more than 127 bits (asserted by the test with
  big integers) — the winning crossing and the entry feet equal to the exact rational oracle's on both targets; two
  triangles entered at exactly the same parameter (an exact tie found by the comparison, the lower key winning); and the
  comparison itself against big-integer cross-multiplication on 10⁵ random pairs at the bounds; **the oblique approach** (finding r19-3): from
  `(−75, 0)` by `(150, 150)` mm toward the 2 mm, 590 mm rail — the second settle at the advance's entry into the rail's
  top, `(0, 75)`, the walker on the rail that tick (support identity asserted), beside the perpendicular case; **a
  triangulated tread** (finding r20-4): the same rail with its top split at `y = 75` mm, the lower triangle holding the
  least key, approached from `(−75, 1)` by `(150, 149)` mm — the second settle at the path's first entry into the
  connected top, `y = 75.5`, the walker on the rail (support identity asserted), and the unsplit rail giving the same
  carriage-local outcome; the 591 mm rail under both approaches never crossed; **a
  descending carriage** (finding r19-4): the 590 mm box and its floor on a carriage descending 60 mm during the walker's
  120 mm approach from 100 mm short — `c_h` carried to the end pose reads 590 mm, the step-up succeeds exactly as on the
  parked carriage (the support-local outcomes equal), where a hit-time comparison would read 600.4 mm; **a rising
  carriage** (finding r20-2): the same box and floor on a carriage rising 60 mm during the approach — the feet transported with the
  carriage first, the step-up committed, and the parked, rising and descending fixtures ending at the **same
  carriage-local pose**, support and feet height (asserted against each other); a static obstruction over the
  raised path under a rising lift stopping the transport or a leg (asserted which), never penetrated; **which geometry
  each leg tests** (findings r17-4, r26-9), with an independently moving carriage: one whose swept volume for the tick
  stays clear of every leg (the step-up committed, its end offset the row's), one whose swept volume lies on the raised
  path (the leg meeting it stops there; rejected, the backed-off pose kept, then the ordinary slide), and **the
  intermediate-only obstruction** — a narrow carriage bar (20 mm) crossing the advance's path during the tick and ending
  across the middle of the advance, clear of the capsule's settled pose — the advance meeting the bar's swept volume at
  its first leg position, the step-up rejected, the feet on the floor and never over the box, `walk_overlaps` unchanged;
  each pinned across a checkpoint; **the ordinary adjustment beside a moving bar** (finding r27-3): the Player walking
  under a carriage bar at 1,800 mm onto a 500 mm tread that the body clears and the end probe selects, the bar moving
  sideways from 320 to 420 mm from the final capsule axis during the tick (clear of the unraised capsule and of the
  raised capsule at its end pose, through it earlier) — the upward adjustment meeting the bar's swept volume, the walker
  blocked at `f₁`, grounded on the tread with its feet below it, `walk_blocked` counted, and on the next tick, the bar
  gone, the adjustment completing; **both bounds on the box** (finding r27-5): on review r16's 120 mm approach onto the
  590 mm box, the ordinary slide's path at most `|d₀| + 280` s-units, and the step-up's legs within their own bounds —
  the rise at most `g_s`, the advance at most `|d₀|`, the settle within the adjustment bound — each asserted, the
  settle recording the support and no second ground step running that tick;
  the same while walking slowly toward it; a jump beside a 1.1 m box (no landing on its top) and onto a 0.5 m box
  (lands); 349 / 351 mm crouched; a 0.2 m staircase up and down at RunFast; a 0.6 m drop; an overhang; stepping off a
  ledge under a low ceiling; a 0.1 m ledge; a fall at 100 m/s onto a floor; after a relocation, landing on the next
  tick on a flat floor and on a 45° slope walking uphill; **immediately after a membership change, on supports
  translating up and down at 2 m/s and at the admitted 10 m/s** (a carriage and a ship), landing on the next tick by the
  relative crossing (findings r6-4, r8-4: the 10 m/s deck ends inside the probe's span); **a deck rotating through
  vertical on the landing tick** (not a candidate that tick; finding r7-8); **two supports coincident at the tick's
  end** with different support transports — one crossed, one approached from below — in both ordinal orders: the
  crossed one is the support (finding r7-9); the smallest admitted probe (spread 125 mm) on a step, a ledge and a slope.
- **No step through a side door** (findings r12-1, r12-2, r12-8, and round 12's sweep). **Review r12's approach**: the
  standing Player 50 mm short of the 591 mm tread (a start verified clear: the body 362.5 mm from the edge), at RunFast
  (93 mm a tick), for 120 consecutive ticks and again from the clear offsets of 100 and 120 mm and the measured touching
  pose (finding r14-7), **against a finite box** (591 mm high, 600 mm deep, 2 m wide; finding r13-1): at
  every tick the support is the floor (its identity asserted), the feet at the floor's height within one s-unit (riser
  blocking: no ride up the edge), the feet's horizontal position never past the box's near face less the body's contact
  offset (about 27 mm) and never inside the box, the tread never a support; the same from the far side against the
  other face; and walking along the face, the walker slides along it at the floor's height. A 589 mm box beside it is
  climbed (the body clears its edge, the probe steps onto it). **Review r12's moving slope**, on
  both targets: an airborne crouched Player at the origin over a 45° ship deck `z = x`, the ship translated by `(−160,
  0, +160)` mm in one tick — the deck found as a start contact at `t = 0`, the crossing passed, the feet adjusted up
  320 mm onto it, grounded with its clearance; the same deck rising 160 mm vertically only (found at `t > 0` as
  before). **The depth cutoff alone** (finding r13-6), on both targets: a synthetic admitted stance (radius 150 mm,
  leg gap 340 mm, probe radius 62.5 mm, `maxClimbAngle` 50°: `g + r_g` = 402.5 mm = 1,449,000,000 s-units) airborne
  over a ship deck `z = 0.75 x + 0.75 y` (46.7°, walkable) at rest, the ship moved in one tick by exact lattice
  displacements `(−566,000,000, T_y, +590,190,000)` s-units (each axis within the 600,000,000 limit), so that with the
  tick's fall of 9,810,000 s-units `−h₁ = 590,190,000 + 9,810,000 + 0.75 (566,000,000 + |T_y|) = 1,449,000,000 − 0.75 (566,000,000 − |T_y|)`: at `T_y = −565,999,996`
  (`−h₁` three s-units inside `g + r_g`) the walker lands on the deck; at `T_y = −566,000,004` (three outside) it stays
  airborne — the same deck, owner and walkability, only the depth differing. **Grouping** (findings r12-8, r13-7): three flat supports 0.75 µm apart under the probe. **With the ordinals
  fixed**, the BVH's child order reversed and the triangles' insertion order permuted: the same groups (`{first,
  second}`, `{third}`), the same recorded support, and byte-identical checkpoints. **For each of the six ordinal
  assignments**, a fixture of its own: the expected winning key (the least passing key of the first candidate group),
  its `c_z` and plane height computed independently by the test from the geometry and the assignment, the motor equal
  to it, and that fixture's checkpoints equal across both targets and after a restore (the winner, and its height by up
  to 0.75 µm, differ between assignments, by design). **Revalidation** (round 12's sweep): a supported walker on a deck that rolls past `maxClimbAngle` — the
  support dropped that tick (the airborne law), never kept by the grounded law.
- **Blocked, never rolled back** (findings r5-8, r8-3). A step under a low ceiling: the walker stays at `f₁`, grounded
  on the step's support, `walk_blocked` counted, its capsule clear, and it rises onto the step where the ceiling ends;
  **review r8's rider raised 100 mm under a ceiling 40 mm above its head**: the capsule is never closer than
  `r − 0.5 mm` to the ceiling at any tick (asserted on the committed pose, not only termination), and **the stopped
  transport** (findings r23-1, r26-1): on the tick the ceiling stops the rise, the transport sweep meets the ceiling and stops at the skin (asserted, with the
  lag), the deck passing below the body, no triangle joining the overlap set,
  `walk_overlaps` unchanged and `walk_blocked` counted once, the feet held below the ceiling while the deck rises past
  them (their height below the deck asserted at every tick), `grounded = 1` with the deck triangle as the support,
  `support_vel` the carriage's step and the stored `vel` the tangent velocity on the deck; checkpointed on that tick,
  restored, and the next tick — the transport stopped again, the same pose, support, counter increments and velocity — equal to
  uninterrupted execution, on both targets; an upward-moving
  support under a low ceiling for 600 ticks, **through all three phases of a sustained pinch** (findings r24-3, r25-5), in two fixtures, each with its
  transition ticks derived independently from `γ` and each tick's increments, support, `grounded` and feet height
  asserted, checkpointed on the tick **before** the first penetrated tick and again on the tick **before** support loss,
  each restored, and every tick through support loss equal to uninterrupted execution, on both targets: **the direct
  transition** — the Player on a synthetic deck stepping exactly 210,000,000 s-units (58⅓ mm, the C2's 3.5 m/s cruise)
  every tick of the fixture under a fixed ceiling 40 mm above its head, the feet held at `ĥ` above their start —
  **asserted inside the cast contract's interval `[39 mm − 2δ_h − 1 s-unit, 39 mm)`** (finding r28-5), its exact value
  bit-equal on both targets and across the restores, never asserted as exactly 39 mm — the probe's reference those held
  feet (finding r27-4), so that after ten and eleven steps the deck stands about 544⅓ and 602⅔ mm above the feet, the
  transition ticks below **computed independently by the test from that interval** (each holds for every `ĥ` in it): transport lag
  (`walk_blocked` alone) through the tenth step, **no tick ending inside the touching band** (asserted), the eleventh
  the first penetrated tick (`walk_overlaps`'s first increment, by Phase A's start classification), the later ticks counted by the
  start classification, **step 15 the last supported** (`γ_end` about 836 mm, the deck still the support, checkpointed
  there), **step 16 the first without a candidate** (about 894⅓ mm: `grounded = 0`, support cleared) and the airborne ticks
  from step 17; **the touching tick** — the same with the deck's step or the headroom chosen (and pinned) so that one tick
  ends with `γ` inside `[g − 2δ_h, g + 0.5]` mm: that tick's deck touching, uncounted (`walk_overlaps` unchanged), the next tick the first penetrated one, then as above; **a ceiling carried by the lift** 60 mm above a rider the carriage lifts 100 mm with a 100 mm tread: the adjustment stops at the carried ceiling, never penetrating it (finding r9-5); an airborne landing under a ceiling one skin too low (blocked, grounded,
  never sinking).
- **Riders, transport and moving carriages** (round 26: no member pushes a walker; findings r10-1, r26-1, r26-2).
  **The transport, swept** (finding r26-1), on both targets: a walker in a hangar frame standing on a ship's ramp
  outside the ship's grid, its capsule 40 mm clear of a fixed hangar wall, the ship **translating** so that the ramp
  carries the feet 100 mm toward the wall in one tick (within `V_sup`) — the start clear (asserted by the oracle's start
  classification), the transport stopping a skin short of the wall, the committed pose's distance to the wall at least
  `r` less the skin's tolerance (asserted), never a start penetration on the next tick, and the rider lagging its ramp by
  the remaining 60 mm (declared); the same with the ship **yawing** about a pivot so that the ramp point's chord carries
  the feet toward the wall — the committed pose clear likewise; and, as a control, the same ramp with the wall 200 mm
  away — the full transport, the feet on the ramp point. **A descending cabin** (finding r27-1), on both targets: the
  Player on a carriage descending 100 mm a tick for 60 ticks with a ceiling **on the same carriage** 40 mm above its head
  — standing with zero input and walking into the cabin's carried side wall, `walk_overlaps`' increment **zero** on every
  tick of the 60 (the transport's classification ignores the rider's own carriage; Phase A's, at the carried feet, finds
  the ceiling 40 mm above the head), the moves stopped a skin short of the carried geometry, the feet on the deck; and
  **a jump toward the carried ceiling** (finding r28-4): on the takeoff tick the Player rises about 52.2 mm relative to
  the cabin, meets the ceiling and stops a skin below it — `walk_overlaps`' increment **zero** on that tick, the support
  cleared; on the next tick the walker is airborne, no longer the carriage's rider, and its start classification meets
  the cabin's whole swept volume for that tick (its end cap about 99 mm into the starting capsule) — the **declared
  non-rider overlap**: `walk_overlaps` incremented by one, no push from the overlap, and the walker's own airborne
  motion asserted **independently** (finding r29-5): it inherited the achieved −100 mm a tick transport on takeoff, the
  ceiling having removed its cabin-relative rise, so this tick it travels **−102.725 mm** along Z (gravity's 9.81 m/s²
  added first), asserted before restored and uninterrupted runs are compared (so a run that froze the walker fails);
  checkpointed on the takeoff tick, restored, and that next tick's increment and pose equal to uninterrupted
  execution, on both targets. **Support-relative velocity** (finding r27-2), parked and moving: a rider
  walking 30 mm a tick into the full-height front wall of its own carriage, the carriage once parked and once advancing
  60 mm a tick along the same axis — the rider's carriage-relative pose and velocity equal in both at every tick; the
  published `UcMotion` velocity along the axis exactly 0 parked and exactly the carriage's 60 mm a tick (3.6 m/s)
  moving, never a recoil on the next tick; the rider then released from the moving carriage (its support removed for a
  tick) carrying 60 mm a tick; after a blocked carry (the moving carriage's rider stopped by a fixed obstacle) the
  stored velocity the transport achieved plus its own response; on a takeoff from the moving carriage the achieved
  transport plus `v_j`; each checkpointed and restored, the next tick equal to uninterrupted execution, on both targets. **The jump after a
  blocked carry** (finding r28-1): a carriage advancing 60 mm a tick horizontally, a fixed wall 40 mm ahead of the rider's
  capsule, a jump with zero horizontal input — the transport stopping a skin short of the wall (its achieved horizontal
  part inside the cast contract's interval below 39 mm), Phase A's jump parallel to the wall taking the no-hit exit, and
  the stored and published horizontal velocity **the achieved transport**, never the requested 60 mm a tick; checkpointed
  on that tick and restored, and on the first airborne tick the walker's horizontal displacement equal to uninterrupted
  execution (blocked by the wall within its skin), on both targets. **Transport past a counter-travelling lift**
  (finding r28-3): a walker in a hangar frame on a ship's external deck, the ship carrying the feet 100 mm toward the wall
  of the ship's own lift 40 mm clear while that lift travels 100 mm the other way relative to the ship (the wall fixed in
  the hangar) — the lift's swept volume an obstacle to the transport, the achieved transport stopping a skin short of
  the wall, `walk_overlaps`' increment zero on that tick and the next; and the co-moving control, the lift parked in the
  ship — the full 100 mm transport, `walk_overlaps` zero; and **a parked lift wall behind** the walker (finding r29-2),
  40 mm clear, the ship carrying both forward 100 mm — the parked carriage part of the ship's rigid part, the full
  transport, `walk_overlaps` zero on that tick (round 28 compared the starting feet with the wall's end pose and found
  60 mm); the parked wall ahead likewise; **the other owner** (finding r30-4): the walker standing on the **parked lift**,
  a fixed ship wall 40 mm behind it and one 40 mm ahead, the ship carrying both forward 100 mm — the ship's fixed
  geometry part of the parked support's rigid part, the full transport, `walk_overlaps` zero; and the counter-travelling
  lift kept as the blocking control; all on both targets.
  **Swept-prism faces** (finding r27-6), each against an independent swept-volume query (the exact distance from the
  capsule axis to the convex prism, in rationals): a walker overlapping a carriage's **start cap** while its **end cap**
  is clear — face `0` alone in the overlap set, face `1` and the sides still met by a move toward them, and at the commit
  check the physical triangle not exempt; a walker met only by a **side** face of a carriage passing beside it — the
  hit's face ordinal and normal asserted; the BVH's traversal and the triangles' insertion **reversed** — the same faces,
  hits and overlap set; and a **zero-travel** carriage — face `1` alone, no caps or sides queried. **A transient face is
  never a support** (finding r28-2): the Player's feet at `z = 0` stepping down toward a floor at `−400` mm, a horizontal
  carriage plate at `z = 400` mm whose near edge starts 200 mm from the feet and recedes to 366 mm during the tick — the
  125 mm probe selecting the floor, the downward adjustment stopped by the plate's **start cap** about `z = −251` mm,
  the plate's end cap clear — the walker **held** there, `grounded = 1` with **the floor** as its recorded support (its
  key asserted, never the plate's), `walk_blocked` counted, the published velocity the tangent velocity on the floor;
  checkpointed on that tick, restored, and the next tick — the plate gone, the adjustment completing onto the floor —
  equal to uninterrupted execution, on both targets; and **the plate translating along its own edge** (finding r29-3)
  instead of receding — its start and end caps stopping the descent at the same point and time, the support chosen
  among the physical triangles within `r + 2δ_h` at the **reported hit pose** (finding r30-3: met at a 200 mm
  horizontal offset, the backed-off pose leaves the plate about 361.001 mm from the axis): the plate's end cap recorded
  (its key asserted), as with a parked plate, `walk_blocked` not counted, the committed feet the backed-off ones and the
  support's transport taken at them; the receding plate kept beside it (the floor recorded, the walker held). **A moving carriage reaching a walker** (findings r10-1, r26),
  each checkpointed on the first overlapping tick, restored, and the next tick equal to uninterrupted execution: **a
  free walker under a descending ceiling** — in zero gravity, at rest, a carriage-mounted ceiling 60 mm above its
  capsule descending 100 mm a tick — the walker inside the ceiling's swept volume at Phase A's start classification:
  counted in `walk_overlaps` on that tick, **not displaced** (its position and velocity unchanged), the carriage passing
  through it, its end offset the row's; once the ceiling has passed, the walker moves freely and its distances return
  above `r − 0.5 mm`; **a walker beside a static wall** reached by a carriage wall moving 100 mm toward it — the same: never
  closer to the static wall than its start distance, counted, not displaced; **a walker that walks toward a
  descending carriage's path** — stopped a skin short of the carriage's swept volume for each tick (it never enters
  space the carriage occupies at any time in that tick, asserted against the carriage's poses at the tick's start, its
  end and its midpoint); **a walker following a receding carriage wall** at 110 mm a tick while the wall recedes
  166.7 mm a tick — never closer to the wall's swept volume than the skin, never pushed, the trailing gap over 120 ticks
  reported (no bound asserted; Declared). **The lift's own route** (finding r26's acceptance): over the C2's automation
  route — every leg up and down with riders and with walkers waiting at the landings and on the pad — and over the
  clearance scenario's runs, `walk_overlaps` stays **zero** for carriage geometry (asserted per tick): the departure
  check keeps walkers out of the path, the gate and landing doors are closed while the carriage moves, and closes wait for
  their doorways. **Review r15's velocity case**, an airborne `(100, 100, 0)` m/s against a zero-allowance wall of
  normal `∝ (−2, 1, 0)` — the stored velocity `(50, 100, 0)` m/s (within the per-axis limit and not into the wall)
  through the tick, its publication, a checkpoint and a restore, the next tick equal to uninterrupted execution. **The
  takeoff tick** (finding r15-8): a standing jump on a flat floor into a 45° overhang — the move answered with the
  overhang's full normal, the remainder sliding along it within the four iterations, the next sweep accepting it, and
  the stored velocity the takeoff velocity projected along the overhang (asserted). **Convergence by the next sweep's
  predicate** (finding r18-2): review r18's static walls `x ≥ 0`, `y ≥ 0` and `d = (−3,600,000, −12, 3,600,000,000)`
  s-units — `(0, 0, 3,600,000,000)` on both targets, the `y` wall added by the rounding check within the 32-addition cap;
  **with both walls in `W`** the proposal still `(0, −12, Z)` (within `E` of `y ≥ 0`), its rounding refused, and
  **step 3's next candidate** `(0, 0, Z)` from `A = {x, y}` accepted (asserted: the step that returned it, and that the
  fallback is never entered; findings r19-1, r21-2), the metre along Z kept. **The fractional projection** (finding
  r20-1), beside it: walls `x + y ≥ 0`, `y ≥ 0` (static, zero allowance), `d = (−100, −101, 3,600,000,000)` s-units — the
  diagonal wall joins `W`, the proposal `(0.5, −0.5, Z)`'s roundings ranked by distance to `d` — `(0, −1, Z)` refused on
  the diagonal, then `(0, 0, Z)` — `F` accepting `(0, 0, Z)`, the metre along Z travels, the `y` wall never joins, no
  fallback, on both targets. **Near-parallel walls, unmerged** (finding r20-3): zero-allowance walls `∝ (50000, 1, 0)`
  and `(50001, 1, 0)` with `(−72000, 3,600,000,000, 0)` s-units, in both constraint orders and both travel directions —
  the response passes `F` on both originals, the next sweep accepts it, the travel along the walls kept. **The split's
  allowance** (finding r22-3): a hit at a fractional `t′` whose F8-9 split is non-collinear — its components summing
  exactly, `|m| + |x − m| − |x|` below `2√3` s-units, and the tick's committed path (the sum of its moves' lengths,
  computed exactly by the test) at most `|d₀| + 280` s-units, on both targets. **The support-plane condition** (finding
  r22-1), on both targets: review r22's ceiling — the Player grounded on a level static floor under a static ceiling
  descending 1 mm per 2,000 mm of forward travel, started in the lower touching band at zero allowance — under a
  sustained 100 mm forward demand for 600 ticks: the feet's height exactly the floor's at every tick, the support the
  floor, no forward progress into the ceiling, the head's distance to the ceiling never below its start, and a sideways
  demand along the ceiling travelled in full; the same fixture with the ceiling exactly parallel to the floor
  (`n_t = 0`: the forward demand travelled in full); on a 30° static support under a ceiling tilted 1:2,000 toward it,
  the feet never below the support plane and at most 2 s-units above it after each response; and the 1:2,000 ceiling on
  a carriage descending onto the grounded walker — counted in `walk_overlaps`, the walker not displaced, the feet's
  height the floor's. **Moving carriages beside a refused riser** (findings r23-2, r24-1, r25-1, r25-2, restated: the
  carriages are obstacles), each on both targets and **in both contact orders** (the members' canonical keys swapped),
  the Player standing on a level static floor short of a 591 mm box (its lower sphere touching the box's top edge at zero
  allowance) under a 100 mm forward demand, the committed feet asserted **on the approach side** — never past the box's
  near face less the body's contact offset — and the feet's height the floor's: **a carriage wall moving 1 mm along
  `+Y`** into the walker from 20 mm short (review r23) — counted, not displaced; **the same wall rising 20 mm** (review
  r24) — likewise; **the two-hit riser** (review r25-1): from 28 mm short, a carriage that would have lifted the walker
  3 mm — Phase A's forward move blocked by the riser with nothing lifting the walker (asserted: `h` unchanged), the
  carriage counted where it reaches the capsule, the feet on the approach side for 120 ticks of sustained demand (round
  24's joint solve left them 13.40 mm past the riser); **two moving carriages** (review r25-2): from 20 mm short, the
  591 mm box on a carriage translating 1 mm along `+Y` (parallel to its edge) and a second carriage whose face of normal
  `∝ (0, 1, 1)` rises 20 mm toward the body — Phase A blocked by the translating riser's swept volume, neither carriage
  moving the walker, the feet on the approach side (round 24's joint solve allowed about `(100, 10, 10)` mm). **The
  contact predicate's sign** (finding r21-1): a static zero-allowance wall of normal `+X` (the walker on its `+X` side)
  and the remainders `(−1, 0, Z)` (inward), `(1, 0, Z)` (outward) and `(0, 0, Z)` (tangent), `Z` = 3,600,000,000
  s-units — for each, `F`, the touching rule's block and the next sweep's start classification agree: inward refused
  and blocked, outward and tangent accepted and not blocked; the same three motions against the same wall on a ship
  parked at yaw 60° (its ship-local normal `+X`, the walker-frame motions chosen so their carried values are inward,
  outward and tangent), with the same agreement, on both targets. **A rotated member's frame** (finding r19-2): review
  r19's ship parked at yaw 60°, a zero-allowance wall of ship-local normal `∝ (1, 2, 0)`, walker-frame displacement
  `(3, 2, 3,600,000,000)` s-units — the walker-frame rounding refused by the member-frame check (F4's carry gives
  `(3, −2)`), `d` refused again as the proposal, and step 3's projection onto the wall rounding to `(4, 2, Z)` (carried
  `(4, −2)`, zero normal progress), the expected point derived independently; the whole metre along Z travelled, and
  the next sweep (in the ship's frame) accepting the result, on both targets. **The fallback itself**: a rotated-wall
  fixture found by the test's own search over small displacements at that yaw and then pinned, whose step-3 candidates'
  roundings all fail and whose fallback step along the one direction `u` is accepted, and one with two failing
  constraints whose `u` is their normalised normal sum. **A non-zero allowance through a rotated member** (finding
  r29-k5): the yaw-60° ship's wall touched at `δ = r − 0.2 mm` (allowance 0.05 mm = 180,000 s-units) — inward motion of
  180,000 s-units along the carried normal accepted by `F` and by the next sweep's touching rule, 180,001 refused by
  both, on both targets. **The support-plane equality on a slope** (finding r29-k3): a walker on a 30° static support
  whose response is forced to the fallback by a rotated wall — the fallback's direction projected into the plane, the
  response's `|h(x′) − h(d)| ≤ 2` s-units and the stored velocity's likewise in v-units, a response at `h = 0` with
  `h(d) = 100` refused, and the blocked response `x′ = 0` reached only as the loop's last step. **A dense contact** (finding r17-6): a capsule touching 1,024
  distinct planes (a fan of facets around it, no two coplanar) — the response equal to an independent offline solve of
  the same problem, the solver's work counter at most `424 c_F + 1,920` per solve (§4.5), airborne and grounded; the
  same fan in the **velocity** solve with a velocity whose projection exceeds the per-axis limit on two axes, so that
  `W` holds contacts and limit faces at once (asserted); review r15's velocity case with `W` = {the wall, the `+Y` face}
  asserted; at most 8 solves a tick asserted; and a fixture where 32 additions do not converge resolved by `x′ = 0` and
  counted. **A riser on the rider's own lift** (finding r14-4): review r14's 591 mm box and its floor on one carriage,
  the Player approaching from 50 mm short at RunFast, once with the carriage at rest and once rising at 3.5 m/s — the
  feet's positions relative to the carriage equal at every tick (within one s-unit), the box never crossed.
  **The integer split** (findings r11-5, r26): a walker whose first hit in a tick is a static wall at a fractional `t'`,
  in the same tick meeting a moving carriage's swept volume — the walker's split and its committed pose equal to an
  independent integer recomputation from §4.5's formulas, the carriage's end offset the row's.
- **Slopes.** **The carried up direction** (finding r33-2), on both targets with identical results: a ship whose
  canonical orientation in the hangar frame is `[453782946, 0, 0, 973140557]`, a level ship-local deck (about
  50.000005° from the hangar's up, 8.7 · 10⁻⁸ rad beyond the Player's 50°) under a hangar-frame Player. **Selection**:
  the ground step refuses the deck and the walker stays airborne. **Revalidation**: the walker grounded on the same
  deck with the ship rolled 49.99°, its feet on the roll axis (so the transport stays within `V_sup`), the ship then
  turned to that quaternion, so on that tick the support fails and the airborne law runs. **Restore**: a checkpoint naming the deck as that walker's support at that orientation is
  refused, and the same at 49.99° is accepted. Beside each, `ẑ_m`'s bits pinned, and the ppm axis
  `(0, 766044, 642788)` asserted to give the opposite answer, so the test fails if walkability ever reads it.
  Synthetic actor sections with `maxClimbAngle` 20°, 50° and 70°: ramps 0.01° either side of each; flat →
  ramp → flat; a ramp edge shared by a walkable and a non-walkable triangle (walkable, whatever the order); **the
  feet-to-plane distance at most one s-unit at every tick** walking up, down and across planar 30°, 45° and 50° slopes
  (finding r5-8); **the slope rule** (finding r9-8): an actor at equality (`r_g sin θ tan θ = g ÷ 2`) standing still on the steepest walkable slope, grounded at every tick, and reacquiring it after a hop; review r9's 60° actor refused at admission. **The stance clearance rule** (finding r10-3): an actor of radius 800 mm at 60° with the least leg gap the rule admits there, `g = 804` mm (`(g + r) cos θ = r + 2 mm`; its Crouch row likewise at equality), standing still on a 60° plane for 600 ticks and reacquiring it after a hop — grounded at every tick, the capsule never touching its support (distance `≥ r + 2 mm − E`) — and the same at the valley where it meets a flat floor; review r10's `g = 400` mm actor refused at admission. **The swept landing on an integer-mesh plane** (finding r11-2): review r11's plane rising 4 mm per 3 mm, built from integer-millimetre vertices, and its actor (r 800 mm, 125 mm probe radius, `maxClimbAngle` 53.130103°) — at leg gap 535.001 mm (`μ = 1.0006 mm`) refused at admission; at the rule's least admitted leg gap there, 536.667 mm (`μ ≥ 2 mm`), dropped from 50 mm, 1 m and 3 m above the plane and from a hop: it lands on the first tick its capsule meets the plane (feet below the plane after collide and slide, `h₁ ≤ 0`), is grounded on every later tick with no downhill creep, and walks uphill, downhill and across under grounded input, grounded at every tick. **The uphill speed law** (finding
  r12-4): that actor at RunFast (93 mm a tick horizontally) uphill, downhill and across the 4:3 plane for 120 ticks —
  93 mm of horizontal travel every tick within F8-20's rounding, the horizontal velocity the gait speed, never a hit on
  the support, the feet-to-plane distance at most one s-unit; and at 100 m/s horizontally on a 70° plane, the move
  fitted along the slope (§9.2's bounds asserted). **The tangent velocity at the limits** (findings r24-4, r25-6), on both
  targets: the Player landing uphill on `z = 1.1 x` at 100 m/s horizontally — the stored velocity about
  `(90.91, 0, 100)` m/s (its exact lattice value derived independently from `φ`), its component along the plane's
  normal within one v-unit of zero, published as such; the same landing on a tick that also relocates the walker
  across a grid boundary — the relocated velocity the fitted one; checkpointed on the landing tick, restored, and the
  next tick (the grounded move fitted the same way, its displacement along the plane) equal to uninterrupted execution;
  and downhill, and across the slope, where no axis exceeds and nothing is reduced; **the mixed-sign landing** (finding
  r25-6): an admitted actor (`maxClimbAngle` 70°) landing on `z = 2x + 1.5y` (68.2°) with horizontal velocity
  `(−60,000, 5,700,000,000)` v-units — the stored horizontal velocity `(−42,106, 4,000,056,141)` and rise 6,000,000,000
  v-units, the truncated point `(−42,105, 4,000,056,141)` (rise 6,000,000,002) asserted rejected, on both targets, with a
  same-tick relocation and the next tick after a restore equal to uninterrupted execution; and a fixture where two axes
  bind together and no neighbour fits, taking the 5 v-unit-margin truncation. **The step test beyond the slope** (finding r13-3): review r13's actor
  (radius 150 mm, leg gap 350 mm, probe radius 62.5 mm, 60°, 15 m/s) at full speed up `z = 1.5 x` — on one large
  triangle and across a coplanar triangle seam — grounded on its own plane at every tick, 250 mm horizontally and
  375 mm up per tick; a 351 mm tread on that slope (not coplanar) refused, never crossed, and a 100 mm one (which passes under the
  body) climbed; at the top
  of a ramp, a tread on the landing measured from the ramp's top edge (a 591 mm one refused, 589 mm climbed).
  **Release with the slope's velocity** (finding r13-2): the Player at RunFast down and up a continuous 45° ramp through
  a level ship's grid boundary, both directions — the relocation carries `vel_z = ∓93` mm a tick, the walker is grounded
  again on the tick after the crossing (`h₁ ≈ −2.7` mm), and braking from that tick (input released) stops it within
  the inertia law's ticks on the ramp, steering acting from that tick; at 15 m/s the same, within one tick airborne.
- **Clearance, contact at the start and grazing.** After every tick no triangle outside the overlap set is closer than
  `r − 0.5 mm`; after a hit with `t' > 0` the stated clearance; grazing travel along a wall at `|d̂ · n̂|` 10⁻², 10⁻³
  and 10⁻⁴ for 600 ticks; a capsule whose axis crosses a triangle and one inside a door slab leave in either direction;
  a touching capsule is blocked inward only beyond its allowance (finding r9-4): review r9's tangent capsule moving 1,000 mm along a wall and 0.6 mm inward in zero gravity, and repeated 0.2 mm inward steps from tangent — never closer than `r − 0.25 mm`; **the lower touching band** (finding r10-7): a walker placed at `δ = r − 0.4 mm` from a wall travels 1,000 mm tangentially in full (not blocked, not discarded by the slide), leaves in 0.1 mm outward steps until beyond `r + 2δ_h`, and is blocked by any inward step — never closer than its start distance; the commit check refusing a forged penetrating end and falling back.
- **Opposing touching walls** (finding r12-5): review r12's 360.4 mm capsule centred between walls 720 mm apart (both
  at `δ = r − 0.4` mm), **each wall triangulated with seams every 250 mm** (vertical and alternating diagonal,
  as real hangar walls are; impl PR 2, note i26), moving 1,000 mm along the corridor with 0.5 mm toward one wall, with the two walls' ordinals in
  both orders and the inward component toward each: the full metre travelled in one tick, the distance to the nearer
  wall never decreased, to the farther never by more than `ε`, and over 3,600 ticks of pressing into one wall no drift
  beyond `ε` below the start minimum; never slowed at a seam (the advance non-decreasing); **the seam fixture** (note i26): a
  walker in the lower touching band of one triangulated wall (`δ = r` − 0.05, 0.2, 0.3, 0.45 and 0.499 mm, and
  `r + 0.001` mm), walking along it through seams at 1,000 and 250 mm pitches with no sideways input and pressing into
  it, grounded, never nearer the wall than its start, its travel along the wall equal to a one-quad wall's and its
  distance within 1 µm of it; three walls meeting at a corner, the remainder along their common edge. **The
  narrow wedge** (finding r13-5): zero-allowance walls with normals `∝ (1, 0, 0)` and `(−500000, 1, 0)` and a remainder
  with a clear component along their common edge — the checked rounding chosen with zero progress on `(1, 0, 0)`, the
  next sweep accepting it (asserted by running its start classification on the result), the component along the edge
  travelled.
- **The wedge** (finding r34-a1), on both targets: a grounded Player on the walkable plane `z = x/2` under a touching,
  zero-allowance ceiling `1001x − 2000z ≥ 0`, its demand `d = (1, 0, 1)` s-units after F8-20. **Displacement solve**
  (finding r35-a2 corrected round 34's expected zero): `d` refused on the ceiling, which joins `W`; `d` stays the
  proposal (it violates the ceiling by `999 ÷ √5,002,001 ≈ 0.447` s-units, inside `W`'s tolerance) and is refused
  again; step 3's distant candidate `(1000, 0, 500.5)` and its roundings refused by clause (iv) (`1,118` s-units
  against `⌈√2⌉ + 66 = 68`, asserted on its own); step 4's fallback from `d` along `u ∝ (2, 0, 1)` (the ceiling's normal
  projected into the support plane), whose first step rounds to **`(2, 0, 1)`** — the ceiling `2002 − 2000 ≥ 0`, the
  support within `1 ÷ √5 < 2`, the length `√5 ≤ 68` — **the response**, the wedge opening along +X; **velocity solve**:
  the same wedge in v-units, `u′ = (2, 0, 1)`. Each asserted with the intermediate candidates, and the response length of every accepted Phase A response over the tests of this section
  asserted at most `⌈|x|⌉ + 66`.
- **The slide never leaves an inward remainder** (finding r11-4): review r11's wall with normal `∝ (1, 2, 0)`, a 360 mm
  capsule at `804 ÷ √5` mm (the lower touching band, allowance 0), moving `(1000, −501, 0)` mm and, the other way along
  the wall, `(−1000, 499, 0)` mm (each about 0.894 mm inward): blocked at `t = 0`, projected with the checked lattice rounding, and
  the whole tangential remainder (about 1,118 mm) travelled within the four iterations, the distance never below its
  start; the next sweep's acceptance of every projected remainder asserted (its start classification run on the result); and the ppm projection of round 10 shown to lose it.
- **Narrow phase** against the oracle's contract (§4.5) with its required hits and misses, on both targets (bit-equal
  to each other). **Broad phase and contact query** against brute force, including the C2's open ramp beyond its hull
  box, the carriage at the ground contact, the vacated gate position and a sensor outside the contact reach (finding
  r6-6). **Sparse partitions and the forest bound** (finding r10-9): trees over 0, 1, 2, 3, 8 and 9 triangles (an
  empty partition has no tree and answers nothing) against brute force, each tree's bytes at most `20 m + 32`;
  **the index-build gate**: on the complete recorded `phase1_route` bundle the forest is built, its bytes counted
  against `20 N + 32 T` (at most 104.1 MB) and its build time reported. **No per-actor memory** (finding r13-9): the same
  bundle admitted with 1 and with 64 distinct `actor` sections (different `maxClimbAngle`s) — the session's requested
  bytes after admission differ only by the actor sections themselves, walkability decided per query for each.
- **Locality** (finding r5-9): a walker at its admitted ±2²² mm and one beyond refused at `Create` and `Place`; a walker
  near the origin with an unrelated ship flown to the opposite extreme of F4's range (skipped per axis, no overflow),
  on both targets. **Each query's own swept box** (finding r10-8): a synthetic lift with a 64 m leg whose only pad lies
  near the far end of the leg (the ground contact at about 63 m), its complete box-cast query against brute force over
  every triangle of every member (the pad found, not rejected by locality); and the rebase bound at the longest
  admitted leg in a section at its ±2²⁵ mm extent.
- **Stances.** Each change refused where the new capsule does not fit. **A crouch at an edge** (finding r29-4): an
  admitted actor with a 125 mm standing and a 62.5 mm crouching probe, grounded with its feet 100 mm beyond a flat ledge,
  crouches — the change admitted, the new probe re-run at once and missing the ledge, `grounded = 0` and the support
  cleared on that tick's publication; checkpointed on that tick, restored, and a fresh jump command on the next tick
  consumed and ignored (the airborne law, no takeoff), equal to uninterrupted execution; and the same crouch with the
  feet 40 mm beyond the ledge — the ledge still found, grounded, and the jump taken; **a crouch on the landing tick**
  (finding r30-5): the same actor airborne, landing with its standing probe on the ledge with its feet 100 mm beyond it,
  a crouch requested on that tick — the re-probe run because the walker is grounded after the ground step although the
  tick began airborne, the crouching probe missing the ledge, `grounded = 0` published; checkpointed on that tick,
  restored, and a fresh jump on the next tick consumed and ignored, equal to uninterrupted execution.
- **Commands.** §2.3's cells; `UC_CLAIM` on a walker: `UC_BAD_COMMAND` at admission in a bound session, `DENIED` in an
  unbound one, its lane receipt recovered and restored; §7.3's tests.
- **Gravity.** A ship-frame walker stands in deep space with the C2's grid, floats without one; on a rolled ship with
  its own grid; zero and tilted gravity; in `c2_hangar`'s hangar frame the source is the environment's grid. **A refused
  exit** (finding r11-8): a walker stepping off a carrier translating at 101 m/s in deep space, past the grid and its
  band — at every following tick for 120 ticks: membership and epoch unchanged, the exit retried and refused, the
  sampled gravity the parent's (zero), not the ship's grid; the carrier then slowed below 100 m/s: exactly one crossing
  on the next stage 6; and a destination-clearance refusal on a parked C2 in `c2_hangar` (a rolled exit under a low
  ceiling): the hangar's gravity from the first tick past the band, the membership kept, one crossing once clear.
- **Grid closure** (finding r27-7): a box grid missing its −X face refused at bundle merge and at session admission,
  naming the section, the object and an unpaired edge — and, with the check bypassed in a test build, an axis just
  outside the missing face shown to read inside (the case the check exists for); a grid with a T-junction refused
  likewise; two overlapping closed objects and a closed object split along an oblique diagonal accepted; and the real
  C2's and Golem's grid objects, as the prepared packs quantise them, degenerate triangles dropped, each closed and
  accepted (review r28 checked both prepared meshes against the rule; the archive test prints each object's edge count).
- **Grid containment** (finding r16-4): the indexed `inside(S)` (local boundary query and parity ray) against
  `contact::in_grid`'s brute force: an axis at the centre of a closed 20 m grid box (no boundary triangle near it) —
  inside; inside two overlapping grid objects — inside (per-object parity, no cancellation); on a face, on a shared
  edge and a vertex (the top-left convention); and 10⁴ random axes in and around the C2's and the Golem's grids —
  equal everywhere outside `E` of a boundary, on both targets. **Exact parity** (finding r17-1): review r17's box — X faces at
  ±1,000 mm, the +X face split along the YZ diagonal `(0, 0)–(2000, 2001)` mm — with **both windings**, the centre at
  X = 0 and `1,200,001 ÷ 3,600,000` of the way along that diagonal: inside, the expected membership asserted
  independently (the point is strictly inside the box by construction, over 500 mm from every face), the ray's
  crossing count exactly one, and no exit however long the walker stands there; and a sweep of centres along the
  diagonal's projection at one-s-unit steps — inside at every one.
- **The grid's exit band through the index** (finding r18-1): §5.2's `r/2` fixture and a walker 180 mm outside a flat
  face of a box grid, both run through the indexed queries (the axis box expanded by `r + 2E`) — the face a candidate,
  `dist(S)` 180 mm, no exit; gravity (stage 2), membership and epoch unchanged at every tick; and at `r + 1 mm` the exit.
- **The `Hull` by the capsule's reach** (findings r29-1, r30-1, r31-1, r31-2), on both targets, each asserting **at
  every tick which side of the wall the walker is on** and its membership epoch, with the oracle's start classes
  confirming that no hull triangle outside the grid is ever first met touching or penetrated: a grid face at `x = 0`
  and a closed hull wall at `x = 100` mm, the standing walker from `x = −400` mm **walking at 93 mm a tick** (the axis at
  −307, −214, −121 … mm) — the `Hull` active from the first tick whose inflated sweep reaches the face, the walker
  stopped a skin short of the wall on its near side and held there under continued input, membership and epoch
  unchanged (round 30 walked through it); the same wall approached at **100 m/s** — stopped on the near side, its axis
  about 261 mm inside the face; the wall at **`x = 500` mm** with the axis at `x = −50` mm at 100 m/s — stopped a skin short,
  its axis about 139 mm outside the face, within the exit band, no crossing; **the open-exit control** — the wall's
  opening an aperture, opened, the walker leaving through it, the grid left, one relocation and one epoch increment;
  and **an interior sideways move near the top face** (review r31's geometry): a grid whose top is at `z = 0`, the
  standing capsule's centre moving sideways from `z = −25` to `+25` mm with its lower axis end at least 125 mm inside —
  the axis contained throughout (§5.2: inside, the ship's gravity, membership unchanged), the `Hull` active by the
  capsule's reach, and a hull triangle the grid encloses across the path meeting the walker, which stops a skin short
  of it (the declared trade-off, pinned); and **a buried face** (finding r32-4): a closed 4 m grid box inside a closed
  20 m box, the walker crossing the inner box's face metres from the union's boundary — the `Hull` active (declared),
  an enclosed hull plate across the path stopping it a skin short, the axis contained throughout, the ship's gravity,
  membership and epoch unchanged; and **review r33's rolled wall** (finding r33-3): a hangar-frame walker beside a ship
  rolled 90°, its feet at the ship's local `z = 0`, the ship's grid box between `z = 800` and `1,400` mm, and an
  exterior hull wall of that ship across the walker's path. Entry into that ship is held off by a ship-frame
  obstruction in the destination capsule (§5.2's clearance), so the walker stays in the hangar frame. Walking at 93 mm
  a tick and at 100 m/s, the walker is stopped a skin short of the wall on its near side, and held there under continued
  input for 60 ticks, while the ship-upright membership axis is asserted to meet the box (so the test fails if (a) ever
  reads it). The query's own axis is asserted outside the union, both through the boundary query and through the
  rounded-centre parity ray.
- **Relocation and crossings.** §5.2's membership tests (1 µm inside, `r/2`, `r − 1 mm`, `r + 1 mm`) from both memberships (finding
  r5-10); 20 crossings down and up a synthetic ramp: exactly 20 relocations; the rolled-ship tests; a parent ship at
  500 m/s rolling at 5°/s: the frame-local walk bit-identical to the stationary one; stepping out of a ship yawing at
  30°/s: `Ω × r` in the velocity, `angular` zero, support cleared; an F5 body crossing and a ship crossing in one tick;
  an exhausted membership epoch refuses the crossing and `Place`; a refused carry stops the move; §5.2's F5 and F6
  **Reacquisition** (finding r14-5): review r14's walker supported at the upper edge of a 45° ramp `z = x` ending at
  `x = 0`, its feet 50 mm beyond the edge, carried across a level ship-to-hangar crossing — grounded again on the tick
  after, at that edge, its support the same deck; the same walker crossing while airborne (not grounded before the
  relocation) and an ordinary airborne approach to the edge from below — not landed (the crossing test, `h₀ = −50` mm);
  the flag cleared after the one ground step, restored across a checkpoint on the relocation tick. **Its lifetime**
  (finding r15-7), both checkpointed on their relocation tick and restored: a grounded walker taken through an F5 body
  crossing and then a ship entry in one stage 6, at a finite edge — the flag kept through both, the walker grounded on
  that edge the next tick (support identity asserted); and a grounded walker exiting into zero gravity — the flag
  consumed at the end of its next stage 5 without a ground step, so when gravity returns 600 ticks later in the same
  frame no grounded allowance applies (the crossing test alone).
  cases and §5.2's destination-clearance cases (finding r9-6), and an F5 body crossing of a walker whose destination capsule penetrates (refused, epoch unchanged, retried; round 12's sweep) (an aboard walker across a quantum arrival, entry on the carrier's arrival tick, an `OutOfRange` walker;
  finding r6-9).
- **Stale epochs.** Inputs for the old membership after a crossing and after a `Place`: all `STALE`; §5.4's measure,
  at execution in log order, over the crossing tests and the corpus: zero, with its two pinned cases (finding r6-12).
  **The restored latch's fences** (finding r10-6): a checkpoint with a live latch, each fence mutated independently —
  `pose_epoch + 1`; `membership + 1` at the current frame; `membership + 1` naming the next crossing's destination
  frame; another frame at the current membership — each refused at restore; a latch at an older membership and frame
  (latched before a crossing) accepted, its move applied and its facing ignored; for each accepted checkpoint, the
  next crossing and the ticks after it equal uninterrupted execution.
- **Doors and sensors.** An initially open door is open from tick 0; `UC_DOOR_ORDER` open blocks until
  `k − since ≥ open_ticks`; close blocks at once; **a close on the exact tick a walker moves through the doorway** is
  deferred at stage 1 and the walker is never blocked by it; the deferral ends when it leaves; **a deferred close
  reopened** (the collision stays open, no opening clip blocks); a locked closed door is not opened by its sensor; a sensor opens its door from
  the next tick and closes on tick `t + exit_delay + 1`, `t` the last occupied tick (the strict comparison; finding
  r37-k2); **a rotated trigger** (finding r11-9): a 2 × 0.5 × 2 m trigger yawed 45° in its anchor — its stored AABB equal to the eight corners' enclosure; a walker whose capsule AABB lies in the AABB's extra corner (outside the oriented box) occupies it (Declared), one beyond the AABB does not; two sensors with different delays on one aperture (the
  largest delay seen so far applies from the last occupied tick, the runtime's growing `ExitDelay`: a 60-tick sensor
  left at `t` and a 10-tick one occupied until `t + 50` close the door at `t + 111`, not `t + 61`); a lift-bound door refuses `UC_DOOR_ORDER`; a sensor and a multi-door lift phase on the last
  reserved rows; a ship `Create` beyond the reserve `DENIED`; **the golden pair** (§2.4); **`open → close → open` before
  the opening clip finishes, with a walker touching the closed endpoint** — the close takes effect without deferral, the
  collision never switches to open early, and a restore between the orders changes nothing (finding r8-10); a gear
  aperture refuses `UC_DOOR_ORDER` and keeps its initial row (finding r8-9). **An endpoint activating on a walker** (finding r11-3):
  a walker standing, clear of the closed leaf, in the swing of a hinged door with a zero-duration opening clip, when its
  sensor opens the door at stage 6 — the walker not moved, `walk_overlaps` counted on that tick, the tick's publication
  showing `collision_open = 1` with the walker where it stood; checkpointed on that tick and restored, the next tick equal
  to uninterrupted execution; the walker walks out through the leaf and its distances return above `r − 0.5 mm`; and
  the same with a non-zero clip and a **stationary walker in zero gravity, no carriage** (finding r12-6): counted on the
  tick the clip ends, by stage 5's start classification although the walker does not sweep; checkpointed on the tick
  **before** the clip expires, restored, and the next tick's count and pose equal to uninterrupted execution. **The
  C2's front hatch** (finding r33-5), on the prepared `c2_hangar` bundle through its record: the hatch's links read
  from its `interior` section (source, verb, the two front doors and the ramp as targets) and asserted equal to the
  archive test's resolution; one `UC_DOOR_ORDER` open for the hatch, `APPLIED`, and on that tick the four apertures'
  `UcAperture.target` open, each `since` that tick; for each of the four, a standing capsule swept through its opening
  blocked one tick before its own `open_ticks` have passed and clear from then on (the ramp walked up from the pad);
  then a close with a walker standing in the ramp's doorway: the hatch and the doors close, the ramp's close deferred
  until the walker leaves; checkpointed mid-close, restored, and equal to uninterrupted execution. Synthetic links: a
  toggle target; a two-level chain applied depth-first in link order; a target already at the wanted endpoint, its own
  links not followed; a target reached by two paths in one order, set once; a lock order, which runs no link. **Redundant source orders**
  (finding r37-a3): the C2's hatch opened, the front ramp then closed by its own order, and a second `UC_DOOR_ORDER`
  open for the still-open hatch — `APPLIED`, the ramp still closed and every row byte-equal to before; a synthetic
  source with a toggle link ordered open twice — the toggle target flipped once, not twice; an open-and-unlock on an
  open, locked source — `APPLIED`, unlocked, no link run; a close for a door resting at an authored end it cannot
  play — `APPLIED`, nothing changed; each replayed from the log and across a checkpoint between the orders. Should
  the data author one of the four locked (finding r34-k9), the test unlocks it first and says so. **Per-target
  authorisation** (finding r34-a2): an unlocked source with two targets, one locked and one unlocked, the locked one
  with a link of its own — an open order applied, the source and the unlocked sibling open, the locked target's row
  unchanged and its own link not run; the log replayed from the start reproduces all three rows byte for byte; a
  nonzero `access` word `UC_BAD_COMMAND` under PR 2. **Authored locks and inert ends** (findings r34-k9, r34-k4): a
  door authored locked starts with `locked = 1`, its sensor does not open it, an unlock order then lets the sensor
  open it, and a restore of the authored initial row is accepted with no sparse entry; a free two-clip door with no
  rig-playable `Close` — a close order `DENIED`, its row unchanged. **A sensor-opened link target** (findings r35-a5,
  r36-k1): the target opened by its sensor (`target` open, `by_sensor = 1`); a linked open — the target left alone, `by_sensor` still 1 (the target, being
  sensor-bound, may source no link, §3.2, so non-following is covered by the non-sensor at-end fixture above; finding
  r37-k3); a checkpoint between the link and the window's end, restored; the window
  ends and the door closes on the same tick live and restored; a linked toggle on the same target — reads `target`
  open and closes it at once, `by_sensor` still 1: with the walker gone the window's end finds it closed and only
  clears `by_sensor`, with the walker still in the box the same tick's stage 6 reopens it. **Sensors own what they
  open, nothing more** (finding r36-k1), each live, from a checkpoint before the order and from one between the order
  and the window's end, equal to uninterrupted execution: a **direct close** of a sensor-opened door with the walker
  still in the box — closed at stage 1 and reopened at stage 6 of that tick (`by_sensor` 1, the stroke resumed by the
  credits); the same close **after the walker has left** — closed at once and staying closed, the window's end only
  clearing `by_sensor`; the same two through a **linked close**; a **redundant open** on a sensor-opened door —
  `APPLIED`, nothing changed, and the door still closing at the window's end; a door **opened by an order** before the
  walker enters its sensor — `by_sensor` stays 0 and the door stays open after the walker leaves; a **close-and-lock**
  with the walker in the box — closed, not reopened (locked), `by_sensor` 1 until the window ends; a **lock** of a
  sensor-opened door — still open, closing at the window's end; restore refusing `by_sensor = 1` past its window, on
  an aperture with no bound sensor, and on a lift-bound one, and a `sensor_delay` that is no bound sensor's delay.
  **An explicit reopen keeps the sensor's mark** (finding r39-a5): a sensor opens the door, the walker leaves, then a
  close and an open order before the window ends — the door open, `by_sensor` still 1, and closed by the window's end
  on tick `sensor_last + sensor_delay + 1`, live and from checkpoints after the close and after the open; the same
  orders after the window has ended (`by_sensor` 0) — the door stays open.
  **Settling waits for both strokes** (finding r36-a3): a two-clip door with close playback and completion 90 and 60
  ticks and open playback and completion 60 and 60, fully open, closed for 30 ticks and reopened at `R` — `credit =
  40`, `ccredit = 30`; the playback clock done at `R + 20`, the collision clock at `R + 30`: closed collision and
  unsettled through `R + 29`, open collision and settled at `R + 30` (round 35 settled and opened it at `R + 20`);
  checkpointed at `R + 20` (an unsettled row whose playback
  stroke is done, accepted) and restored, the collision and the settling equal to uninterrupted
  execution; the **mirrored** gate (open 90 and 60, close 60 and 60) opened for 30 ticks (Opening) and closed again at `R` by `UC_LIFT_CALL` action 1 with a stop queued — `credit = 40`, `ccredit = 30`, no deferral (the opening was unfinished), Closing ending at `R + 30` (Waiting) and the departure at `R + 31`, not at `R + 20` and `R + 21`, live and from a checkpoint at `R + 20`; a forged row at `R + 31` still unsettled refused. **Inert shared-clip closes** (finding r36-k2): a
  generic door (no record) whose one clip carries `Open` and `Close` — its close `playable` bit clear, a close order
  `DENIED`, the door staying open; the same clip with a single-procedural record's transition tag — reversed close,
  both bits set; a two-clip record door — its close played forward from its own clip, endpoints and ticks from that
  playback.
- **Lifts.** WP-P5 §10 gives the C2 and Reclaimer's duration and arrival-tick witnesses. The rules check sampled
  positions, monotone travel and exact arrival, including on short and contact-adjusted legs. **The phase machine against the
  runtime** (round 34): every case below is also run, with the same calls at the same ticks, through an independent
  re-implementation of `FSCLift`'s `Tick`, `RequestStop`, `ChooseTarget`, `CloseDoors` and `Arrive` over the same door
  rows (a test oracle, Rust, written from `SCLift.cpp`), and the phases, queues, `retry_stop`, targets and departure
  ticks are asserted equal — **only for cases without a declared difference** (finding r36-k7): the runtime's
  departure path never looks at walkers and delivers a press's door links even when the queue is full, so a case with
  a walker in the leg's path or the gate's swept volume, or a call refused for capacity, is asserted instead against
  the **declared oracle** — the same re-implementation with §6.3's step 3(c) inserted and a capacity refusal applying
  no verb — and also run through the unmodified oracle as a **control**, which must differ exactly where §12 says (it
  departs on the tick F8 starts waiting; it opens the gateway F8 leaves closed). Each case below names which oracle it
  uses where it has a walker or a full queue. On the C2 from the **cold state** (Idle at the hold, doors closed): one `UC_LIFT_CALL` for the hold
  from the hold's call button opens the gate and landing door (open collision after their clips) and the walker walks
  in (finding r4-1); calls queued and refused; Idle → Waiting → Moving → Opening → Open → Closing → Waiting with every
  duration from data and every door-driven phase ending on the tick its doors settle; a walker in the path holds the
  departure (declared oracle; the control departs). **Findings r5-6, r36-a2**: an **initially open lift gate** (a
  synthetic lift), Idle, and a call for another stop at `K`: Waiting at `K` with the gate still targeting open (its
  authored end), closed by Waiting's first arm at `K + 1`, the lift departing once it has settled — checkpointed at
  `K` (accepted: Waiting with `start = K` and the authored target) and restored, the close tick, the occupancy deferral
  and the departure tick equal to uninterrupted execution, and the same row with `start = K − 1` refused; a walker
  standing in the gate (the close deferred, the departure waiting until it
  leaves and the gate's stroke ends; declared oracle for the walker's own hold, runtime oracle for the deferral, whose
  door rows both read); **a walker held in the gate for longer than the playback ticks, and with two
  zero-duration clips from the first deferred tick: checkpointed, restored, and the tick on which the close and the
  departure resume asserted** (finding r6-3); **five queued stops with zero-duration doors, zero `OpenWaitTime` and
  `QueueWaitTime` and a zero-travel contact at each departure, served one arm a tick** — Idle, Waiting, Moving (`n = 0`),
  arrival into Opening, Open, Closing, Waiting … — equal to the oracle tick for tick, a checkpoint at every tick
  restored and equal to uninterrupted execution (findings r6-11, r35-k1); **the first permitted departure** after a
  long gate deferral cleared at `K` (findings r7-7, r36-k6; a 60-tick closing stroke; the deferral clears at stage 6 of
  `K`, so `since = K`), by the phase that waited: **in Waiting** (the initially open gate closed by Waiting's first
  arm) the gate settles at `K + 60` and that tick's Waiting arm departs — Moving at `K + 60`; **in Closing** (an Open
  lift's close with a walker in the gate) the gate settles at `K + 60`, that tick's arm is Closing's — Waiting at
  `K + 60` — and the departure check and `BeginLeg` run on the next arm — Moving at `K + 61`, not `K + 60` as round 35
  read it for both; each live, after a restore at `K` and after a restore at `K + 60`. **Already at the end** (finding r34-k1): a call for the
  current stop with its doors already open (Idle with the initially open synthetic gate): Opening in the call's tick, Open on the next (finding r35-k1); a target
  chosen in Idle with the doors closed: Waiting in the call's tick, departure on the next, no Closing; a door reversed half-way (an open of 60 ticks turned to close at
  30) settles closed 30 ticks later, and turned again at 10 settles open 40 ticks after that, on both a reversible
  single-procedural fixture and a two-clip door (the proportional credit asserted). **A long clip that poses nothing**
  (finding r34-k8): a lift gate whose door call also plays a 90-tick clip moving no aperture object beside its 60-tick
  leaf — open collision at 60, the lift's Opening ending (and its Closing, and the departure check) at 90; **its
  reversal** (finding r35-a1), on a reversible fixture: fully open, closed for 10 ticks with the doorway clear, then
  reopened at `R` — `credit = 80`, `ccredit = 50`, closed collision through `R + 9`, open collision and settled at
  `R + 10` (round 34's single credit opened it at `R`), live and after a checkpoint taken at `R` and restored; a forged
  deferred close with `credit` above `open_play_ticks` or `ccredit` other than `open_ticks` refused at restore (its
  held opening progress, finding r37-a4), and a deferred close restored with legal progress closing exactly its
  remaining stroke after the doorway clears (finding r35-k4). **A deferred close cancelled mid-playback** (finding
  r37-a4): a gateway in a leg's path box with a 60-tick collision and a 90-tick playback stroke, its opening
  interrupted at tick 65 by a close with a walker in its doorway and reopened in the same tick — collision open
  throughout, the row unsettled with `credit = 65`, the shaft check Wait until the playback's 25 remaining ticks end and
  the departure on that tick (round 36 departed 25 ticks early), live and after restoring the deferred row (held
  `credit = 65`, `ccredit = 60`) taken before the reopen; the same deferral cleared instead — the close timed from the
  clearing tick with the credits formed from the held progress. **Clip-age checks near the counter's end** (finding
  r37-a7): a forged unsettled, non-deferred row at `K = u64::MAX − 2` with `since = 0`, both credits 4 and both
  durations 60 — refused, with no overflow (checked in debug, where `u64` overflow panics); a legal deferred row at
  the same `K` with `since = 0` (a walker held in the doorway since tick 0) — accepted. **Equal credits on a one-clock door** (finding r39-a4): a door with
  playback and completion 60 ticks both ways, an unsettled opening at `K = since + 1` with `credit = 0` and `ccredit =
  59`, refused (it would publish open collision 59 ticks early); the reachable asymmetric two-clock reversal of
  round 36 (credits 40 and 30) accepted. **Shaft
  doors and the retry** (findings r7-11, r34-k3): a closed free door in the leg's path box — the retry finds nothing to
  reopen, the leg is cancelled on the first check, its stop leaves the queue, the lift Idle and the next queued stop
  served; the C2's ground leg requested by the Exit Ship row — the belly hatch opening at the press, the lift waiting
  while it moves and departing once it has settled; the hatch closed again (by an `Arrived at` in between) before the
  departure check — reopened once by the retry, then the departure (**retry success**); the hatch's reopen made
  impossible (a synthetic gateway whose source verb closes it) — the leg cancelled after the one retry (**retry
  failure**); a bare ground call (`source` 0) with the hatch closed — cancelled, as the runtime's `sc.Lift.Request`;
  a gear aperture in the path box ignored (finding r8-9); **mixed blockers** (findings r35-a3, r35-k5): a moving free door
  and a settled closed one in the path box, **in both aperture ordinal orders**, each with and without a walker in the
  path, on a bare call — Blocked every time: the retry finds nothing, the leg is cancelled on that tick, the stop leaves
  the queue and `retry_stop` is that stop + 1 in Idle; the same with the call's source able to reopen the closed one —
  the retry applied, `retry_stop` that stop + 1, the stop still queued; each case checkpointed on the blocking tick and
  restored, the queue and `retry_stop` equal (runtime oracle: walkers do not change a Blocked result); the moving door
  alone with a walker — Wait, no retry, the stop queued, `retry_stop = 0` (runtime oracle); a walker alone — Wait
  (declared oracle; the control departs). **The retry persists until a departure** (finding r36-k3, runtime oracle):
  a leg to the ground stop cancelled after its one retry — Idle with `retry_stop` = ground + 1; the ground stop
  requested again by the same source before any departure, with the hatch closed again — the press's verbs open it at
  the call (they are the call's, not the retry's), and if it is closed once more by the departure check, the first
  Blocked check cancels the leg **without** redelivering (round 35 retried again); a checkpoint in Idle between the
  cancel and the new call, restored, equal to uninterrupted execution; a **different** stop requested after the cancel
  — its own retry available, `retry_stop` replaced by that stop + 1 at its Blocked check; any departure — `retry_stop
  = 0` from that tick. **`UcLiftState` before and after a restore** on a descent
  tick and on the arrival tick, with zero-duration Opening settling into Open: identical, `vel` included (finding
  r7-6). **Target choice** (findings r9-12, r34-a3, r34-k7): ascending from stop 1 to 2 with stops 1 and 3 queued
  selects 3, live and across a restore at the arrival, and a zero-travel arrival stores its direction; **`at` first**:
  the lift Idle at stop 1 with `dir = +1` (after a close with nothing queued), then calls for stops 1 and 2 in one stage 1, **in both orders**,
  with nonzero opening and `OpenWaitTime` — the doors at stop 1 reopen at once, Open runs, and only then is stop 2
  chosen; **equidistant stops** queued in both orders with `dir = 0` — the one queued first served, and the checkpoint
  bytes differing between the two orders; **from a ground contact** — the carriage resting 200 mm above the ground stop,
  distances measured from the contact; **capacity with the destination**: Moving toward stop 3 with four others queued,
  a sixth call `DENIED` (the destination counts), a call for the destination `APPLIED` without a new entry; **two presses of one panel** (finding r35-a6): two interactions of one entity
  requesting the ground stop, one whose verbs open the belly hatch and one with none — each found by (entity,
  interaction) to its own ordinal; the first applied queues its source, the second finds the stop queued and keeps
  the first's; a checkpoint with that entry restored; the hatch closed before the departure check — the retry applies
  the first press's verbs and reopens it, and in the reverse order of presses the retry finds nothing and cancels
  the leg; **the
  batching wait**: Open with `QueueWaitTime` 3 s longer than `OpenWaitTime` — Closing on the first tick with `k −
  queue[0].since ≥ QueueWaitTime`. **A call for the current stop** (finding r34-k6, replacing r17-8's merge): with five other stops
  queued, a call for `at` during Open — `DENIED`; with room, during Opening — queued, still queued at the end of the
  tick, still queued on the tick Opening ends (Open with `start = K`, a valid checkpoint state) and removed on the next tick, Open's `start` the tick the doors settled (not restarted); during Open —
  queued and removed in the same stage 4, `start` unchanged. **A call for the destination during the leg** (finding
  r33-1's follow-up, `SCLift.cpp:389`): on the C2, hold → top, a call for the top stop mid-leg — `APPLIED`, no new
  entry; checkpointed mid-leg, restored, equal to uninterrupted execution; on the arrival tick the queue no longer
  holds the top stop, the doors open once, Open lasts while the queue is empty, no second Opening for 600 ticks; the
  same for a zero-travel arrival. **An arrival and its redeparture** on a queued return leg with zero-duration doors and zero waits — arrival into
  Opening, then Open, Closing, Waiting and Moving on consecutive ticks — checkpointed at each tick: the publication and
  the next step identical after restore (findings r8-5, r35-k1). **An odd-width carriage (101 mm) beside a pad edge**: the edge at the box's face hits, 1 mm beyond misses
  (finding r8-13); `UcLiftState.vel` on the departure, ramp, descent and arrival ticks against the offsets; restore in
  every lift phase, including a waiting departure with `retry_stop` set and an Idle, Opening, Open and Closing row
  holding a cancelled leg's `retry_stop`. **Canonical bytes** (finding r15-9): the cold
  Idle row (`dest` the rest stop, `to_offset` 0) and the Idle row reached after a shortened ground leg (`dest = at` the
  ground stop, `to_offset = at_offset` the contact), each pinned byte for byte and in `UcLiftState`. **Restore
  refusals** (finding r34-k5 and §6.3's list), each in every phase it applies to: `at`, `dest` and a queued stop at the
  stop count; a queued `source` of another lift or naming another stop; six entries; a repeated stop; entries' `since`
  decreasing or after `K`; Idle with a queue and `start < K`; Open with `at` queued and `start < K`; **Moving with
  `dir = 0`, and with `dir` of the wrong sign on an ascending and on a descending leg** (finding r35-k2); and the
  runtime-valid between-tick states accepted: Idle with `[at]` queued at `start = K`, Open with `at` queued at
  `start = K`; `retry_stop` nonzero in Moving, equal to `at` + 1, or beyond the stop count + 1 (finding r36-k3);
  `dest = at` or
  `dest` unqueued in Waiting or Moving; `dest ≠ at` or `to_offset ≠ at_offset` in Idle, Closing, Opening or Open; `n`
  nonzero in a door-driven phase; **a Moving `to_offset` off its leg** (findings r36-a4, r36-k4), with stops at −1, 0
  and +1 m, departing 0 for +1 m: `to_offset` −1 m (the opposite side, within the travel, with `dir = +1` and `N` from
  the absolute length valid — round 35 accepted it and arrived by a two-metre jump), +1.5 m beyond the destination
  (outside the travel, and on a synthetic lift with a stop beyond, inside it), and +0.999 m (within 1.1 mm of the stop)
  each refused; a valid shortened leg (+0.5 m, as a contact leaves it) and a zero-travel contact (`to_offset =
  at_offset`) accepted on a leg of at least 10 mm, the latter refused on a 9 mm leg; **the gate targets in Waiting**
  (finding r36-a2): the authored open target accepted only with `start = K`; **forged displacements** (finding r37-a6): an
  in-range nonzero `disp` on a departure-tick Moving row (`j = 0`) and on an Idle row, each refused; the real arrival
  tick's Opening row (`start = K`, the final step of a descent) accepted and its `UcLiftState.vel` equal to the live
  publication; the same row with the step's sign flipped against `dir`, refused; **the arrival bound** (§6.3): a
  displacement larger than a tick at the greatest possible speed is refused, and a zero-travel arrival's 0 is accepted;
  the bound is checked against the plan's steps in the profile tests; **the lift's own doors by phase** (finding r40-a3): a valid Moving checkpoint whose
  gate row is replaced by a locally valid deferred close (`target` closed, `deferred = 1`, both credits the completed
  opening's on a one-clock door) refused, and likewise an unsettled closing gate in Moving and an unsettled or deferred
  gate in Open, each beside a valid deferred close in Closing (a walker in the gate), accepted; **`dir` at rest**
  (finding r40-a4): a lift that rose to an intermediate stop, closed its doors and went Idle, with equidistant stops
  queued behind (first) and ahead, its `dir` changed from `+1` to `0` — refused (restored it would serve the stop
  behind, the live lift the one ahead); `dir = 0` at the rest stop with a pre-departure call queued, and after a
  cancelled first leg, accepted.
- **Ground contact.** On the landed C2 in `c2_hangar` (the prepared bundle through its record, §3.5): hold → ground stops on the pad short of the
  authored stop (WP-P5's 5.966 m and `N` = 268 within one tick and the cast's rounding), the rider stays supported,
  relocates to the hangar frame and steps off onto the pad; ground → hold starts from the contact; **a contact within the
  skin** (zero travel) departs with `n = 0` and arrives on the next tick; **a grazing wall** (finding r35-a4): a wall
  whose normal makes `n̂ · d̂ = −0.05` with the leg, met before the pad — passed, the leg stopping on the pad below it,
  and the same wall at `−0.15` stopping it, the carriage left 0.15 mm (to the s-unit) from it, not 1 mm (finding r37-a5); **a rolled ship**: the C2 rolled until its lift's local downward axis points
  up in the hangar frame — no ground contact, the authored stop used; a leg of 9 mm toward a surface — no contact; with nothing under the carriage the authored stop is used.
  **The box cast's contract** (finding r36-a6), each against the exact rational oracle: a **flush start** — a pad
  touching the carriage box's bottom face where it stands — a start overlap, passed, and a pad below it (or the
  authored stop) ending the leg; a pad 2 µm below the box at the start — detected, a zero-travel leg, its clearance 2 µm (the skin clamped at the start; finding r37-a5); a pad **0.5 µm** below it (finding r38-a6; exact since r39-a1) — detected, a zero-travel contact keeping exactly 0.5 µm, and the next cast from there detecting it again at zero travel, equal to the oracle; a **head-on
  pad** — the reported fraction the exact first contact (clause (iii)), the face normal reported;
  an edge-on hit (a pad's edge meeting the box's edge) — its cross-product normal through the `−0.1` filter; **the
  endpoint tolerance before backoff**: a pad exactly at the authored stop (the box flush with it there) — no contact,
  `to_offset` the authored offset with no skin (round 35 shortened it by a millimetre); 0.05 mm before the stop — no
  contact, likewise; 0.5 mm before it — a contact, `to_offset` 1.5 mm short; 1.2 mm before it — 2.2 mm short, beyond
  restore's 1.1 mm floor; each departure checkpointed and restored at its Moving tick. **The `t = 1` slab miss** (finding r37-a1): review r37's box and triangle (the box's lower corner meeting the first vertex exactly at the leg's end, the face passing the normal filter), cast in the oracle and through `contact::box_cast_exact` — **detected** at `t = 1` by both, asserted on the cast's hit list **before** the authored-stop rule, which then keeps the authored stop (no contact). **The face-entry axis** (finding r39-a1): review r39's box (half extents 100 mm, centred one s-unit above zero in `y`, moving 24,690 mm down) and triangle (`A = (−100, −100, −12,445)` mm, edges `(1,000,001, 0, −15,000,003)` and `(−1, 1,700,001, −1)`), whose lower box corner first meets the face's interior, `n̂ · d̂ ≈ −0.0665` — the face axis wins exactly, the filter rejects it, the leg passes (round 38's binary64 tests chose the `z` slab and stopped at 12,344 mm), `to_offset` equal to the oracle's; **exact ties**: a horizontal pad met face-on (the face and the box's `z` axis tied — the face normal), and a pad's edge met by the box's edge at the same fraction as a box face (the fixed order); seeded casts (a vertex, an edge and a face meeting the box at fractions one s-unit of travel from `0` and `1`, and at random), every result — detection, fraction, winning axis, filter, `to_offset` — equal to the oracle's. **The widest admitted
  operands** (finding r40-a1): review r40's pair — in the parent frame the triangle `(−30,000,000, −30,000,000, −32,000)`,
  `(30,000,000, −29,999,999, −31,999)`, `(1, 30,000,000, −32,001)` mm and its copy 1 mm higher, the ship at quaternion
  `(123,456,789, 234,567,891, 345,678,123, 981,409,428)` with zero translation, its box `[−100, 100] × [−100, 100] × [0,
  200]` mm swept 64 m down — **in both triangle orders**: both face hits pass the filter, the shortened travel
  130,906,683,586 s-units in both orders and equal to the oracle's, and the widest intermediate product asserted below
  2²⁹⁷ in a debug build.
- **Riders.** A ground-stop rider on a ship at rest, translating at 2 m/s and yawing at 10°/s: its velocity carried
  through the relocation and its support transport derived by the next probe; a walker on a moving ship's exterior is
  carried.
- **Timers** (finding r5-12). An unbound checkpoint at `K = u64::MAX − 8` (a low event watermark) with an input latch, a
  sensor window, a door mid-clip, a deferred close and a lift in Moving whose plan ends beyond `u64::MAX`, restored and
  stepped to tick `u64::MAX`: every completed state restores, nothing overflows, the next step is refused. **Paired with F6's preflight** (finding r34-a5): a restored session at an ordinary tick with a walker and a lift in
  Moving whose **event watermark** lacks headroom for one tick (`UC_EVENTS_PER_TICK_MAX` short) — restore and publication
  succeed, and stepping returns `UC_INVALID` before either the walker or the lift advances (their rows, the tick and the
  watermark byte-equal after the refusal); the same with the publication serial one short of its reserve.
- **The prepared start** (`scenario-start`; finding r7-2): `player.start_seat` on the primary vehicle, `vehicle_index`
  0 in the record (`c2_hangar`: no placements; `phase1_route`: the pilot placement's vehicle); a `start_seat` naming no
  `Seat` pose refused by prep and by the deep check; `player_start` seated in every checked-in scenario (note i29),
  with `c2_hangar`'s exit witness (the C2 pilot seat's exit end on its own deck)
  at millimetre precision, grounded, its standing capsule clear; `scenario-verify` checks
  it; for a standing start or an exit witness a seat whose exit end is blocked or has no floor refuses prep, a seated
  start not (the Golem's). **The seat exit at runtime** (note i29, owner 2026-12-03; `tests/walk_exit.rs`), each through
  a checkpoint and restore mid-run: a Golem-like ship landed on a pad — the exit lands on the pad; the same ship
  hovering 3 m above it in gravity — the walker created airborne falls and lands; a moving ship — the walker starts
  with the exit point's transport velocity, exactly the carried value; a ship in a frame with no gravity — the walker
  drifts at constant velocity for 120 ticks; an exit onto the ship's own deck lands there in the ship's frame.
  **The seam fixture through the pack** (finding
  r15-3, r16-7): a level floor of **two coplanar triangles sharing an oblique edge** on the line `2x + y = 2,999` mm
  (integer vertices, e.g. `(1500, −1)`, `(500, 1999)`), so the probe sphere's first contact is the face under its
  centre and the two sides give **different triangle keys** — unlike floors at different heights, where a 125 mm
  sphere 0.4 mm outside a higher tread still meets its edge after 0.00064 mm and the higher tread wins from both sides.
  A seat exit end at `(999.6, 999.6)` mm (0.089 mm from the edge, on the `−` side), stored in µm, survives encode and
  decode; the test first **asserts both keys independently** — the initial support query at the authored position
  selects the `−` side's triangle, and at the rounded `(1000, 1000)` mm (0.447 mm away, on the `+` side) the other —
  and then that `scenario-start` and the deep check refuse the start, naming both; an exit end at `(999.3, 999.3)` mm
  (rounded to `(999, 999)`, both on the `−` side) accepted.
  **The start facing** (finding r20-6), through prep, the deep check and the first publication: an exit end pitched
  30° and rolled 10° — `player_start`'s facing the heading of its forward axis (F8-12), `UC_CREATE` accepting that pure
  yaw, the first published `facing` equal to it; an exit end facing straight down — prep and the deep check refusing it
  by name.
  **Exact seat resolution** (finding r14-2), through
  `scenario-start` and the deep check: `child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot` resolves to the Golem's one
  `Seat` pose in `phase1_route` and `golem_showcase`; the bone name `pos_sit_pilot` alone matches none and is refused, as
  is an id matching two poses in a fixture (a seated start: no pose derived, note i29). **The initial support query**
  (finding r14-6) — the strict derivation of a standing start or an exit witness (note i29; the checked-in Golem records
  carry seated starts with no feet or facing, `c2_hangar` its exit witness), on synthetic packs (`walk_start.rs`) — each through prep, the deep
  check and the first `UC_CREATE` tick: **competing floors** — two level floors 200 mm apart within the interval under an
  exit end, the higher selected, and one 591 mm above the end ignored; a floor 2 mm below the end selected; **a sloped
  floor** (30°) under the end — the feet on its plane at the rounded `x`, `y`, at most 1 mm above it; an exit end within
  half a millimetre of the oblique seam between two coplanar floor triangles, refused with both named (finding r16-7); and in every accepted
  case the walker created at the derived start lands on the selected support on its first tick — **executed by
  `scenario-start` and the deep check** (finding r32-5): an exit end at floor height 100 mm beyond a flat ledge, whose
  initial query selects the ledge's edge, **refused** (the first tick ends without a support), beside an exit end over
  the ledge's tread, accepted and landing on it. **The split route** (findings r8-1, r9-2, r9-3): on the
  prepared `phase1_route` record, `vehicles[0]`, the pilot placement's vehicle and the section owning `player_start`'s
  seat are all `DRAK_Golem`, the placement is in `environments[0]` with `start_environment` 0 and Green Glade's exterior as `environment_level`, the traversal clips re-derived for the Golem, and no ship on Lorville's pad; the prepared `phase1_clearance` record has WP-F10's three placements unchanged; **terrain per scenario** (finding r11-1): `phase1_route` then `phase1_clearance` prepared and both `-Check`ed, then the reverse order from a clean terrain directory and both `-Check`ed again — each pass, the two records naming different terrain levels whose stamps carry their own bundle digests, and a record edited to name the other scenario's terrain level refused by the deep check. **The contact gate's selection, end to end** (findings r9-3, r10-11): on `phase1_clearance`, `-Vehicle DRAK_Golem -Environment 0` (the **non-pilot** Golem, its one placement, in environment 0 — the start environment is 2, so without `-Environment 0` the rule selects no placement and the run is refused before PIE, which is also asserted; finding r16-8), and `-Vehicle CRUS_Starlifter_C2` with `-Environment 2` (the pilot, the large hangar) and `-Environment 1` (the second C2, Lorville) — each run's PIE log shows the selected `vehicles[]` index and placement, the streamed package equal to that entry's level, its level digest and the Rust half's pack digest equal to the record's, and **the probed actor's observed placement binding and its root against the placement's derived resting transform, its gear points on the posed surface** (findings r11-11, r12-3; the resting transform from the prepared packs: the C2's lowest gear point 16,265 mm and the Golem's 2,643 mm below their roots); **the negative case**: the Lorville run handed the pilot C2's actor fails before any probe; `-Vehicle CRUS_Starlifter_C2` without an environment that selects one placement, and a multi-vehicle record without `-Vehicle`, refused; `c2_hangar` unchanged without either. **First-person starts** (findings r10-13, r11-10): a definition with `"camera": "first"` and one with no camera (the default) each refused at source load without `start_seat`, an orbit one accepted without it; on a clean tree (no packs, no records) source load of all four checked-in first-person definitions succeeds and prep then resolves their seats; a record whose `player_start` seat differs from the definition's `start_seat` refused by the shallow check; record-only startup (`record_only_startup.ps1` for `c2_hangar`, `phase1_route` and `golem_showcase`) passes with the packs moved away; **the synthetic definitions migrate**: the default-first ones built by `UCScenarioTests.cpp`'s `Definition` helper, `SCPrepareDeepTests.cpp` and `scenario_verify_tests.rs` gain a `start_seat` (and their records a matching `player_start`), the case "camera defaults to first" (`UCScenarioTests.cpp:297`) now also asserts the `start_seat` requirement; **the route assertions move** (`UCScenarioTests.cpp:367`: three environments started in the third, three placements with the first the pilot, two vehicle classes) to `phase1_clearance`, and `phase1_route` asserts its migrated form — three environments started in the first, one placement (the Golem, pilot), one vehicle class `DRAK_Golem`, its terrain mesh unchanged; `golem_showcase`'s and `phase1_clearance`'s prepared records carry a **seated** `player_start` (note i29; review r2 of PR #107, finding 5): `mode` `seated` in the Golem's and the C2's pilot seats, its `vehicle_index` and `seat` the definition's, with no `feet_mm` or `facing_udeg` (no standing pose is derived for a seated start without an exit witness; the exit is decided at runtime). **F10's two record-shape negative cases keep running** (finding r22-7): after the split `phase1_route` has one pilot placement and one vehicle class, so `UnrealCitizen.Prepare.DeepRefusals` would skip its **wrong-environment** case (it moves only a non-pilot placement, `SCPrepareDeepTests.cpp:403`) and its **wrong-vehicle-level** case (it needs two vehicle classes, `:420`) and still pass; PR 2 runs `DeepRefusals -UCDeepScenario=phase1_clearance` explicitly, where both apply, and the test **asserts that each case executed** with its expected refusal — a non-pilot placement moved to another environment with its pad mount, refused by `scenario-verify`; `vehicles[1]` pointing at `vehicles[0]`'s level, refused naming that level — failing if either guard skipped it; on `phase1_route` it reports the two cases as not applicable by name instead of passing silently, and WP-F8's verification records both invocations.
- **Real packs (ignored, at prep).** **Openings under the `Hull` rule** (finding r31-1's trade-off): for the C2's rear
  ramp and side door, the Golem's entry door and every aperture the automation walks through, each opened, a standing
  capsule swept from inside the grid out through the opening with the `Hull` active meets no `Hull` triangle (any that it
  meets named, and reported before PR 2 merges). The C2: the N4 corridor loop (39 laps); the ramp crossings in `phase1_clearance` (the C2 on a route hangar's pad, a grid-bearing frame; `c2_hangar` creates no walker, implementation note i6);
  reachability of every automation waypoint by walking with scripted door and lift calls (the ladder's top waypoint is
  Part B's). **The Golem**, in the recorded `phase1_route` bundle, **split by pad** (§5.3, finding r10-4): **at Green
  Glade's exterior pad** (the record's own placement, the Golem created at its resting transform by §8's rule, finding r12-3): the seated start's exit (note i29) —
  the walker created in the exterior frame (outside the Golem's grid) and **the zero-gravity outcome asserted** (`g = 0`
  from F5's walk, airborne, no probe, input ignored, velocity kept, `grounded = 0` at every later tick: it drifts,
  Declared, §12); and the departure (the Golem lifted off with the player seated). **At the Lorville hangar** (the Golem placed by the test on the
  free pad at its resting transform, the same rule, finding r12-3): the path from the pilot seat's exit end to the hangar floor, the frame switch, grounded under the
  hangar's grid, and the walker controllable on the floor and back into the Golem. **The Golem's entry door** (finding r14-1), from its
  initial (closed) state: `UC_DOOR_ORDER` open accepted (not `DENIED`), its open collision after the clip's ticks, and the
  walker walking through it out of the Golem; a close behind the walker after it has left.
- **ABI, checkpoint, corpus.** v3.3 and v3.4 publication callers; mixed coverage refused; `UcWalker`'s Part B bytes zero;
  **the diagnostic counters** (finding r24-5): every comparison of `walk_carry_refusals`, `walk_overlaps` or
  `walk_blocked` across a restore in §10 compares **per-tick increments**; each counter zero after `uc_restore`, the
  restored host's increments equal to the uninterrupted host's from the restored tick on, at most one per walker per tick
  (a tick in which the arrival check, the activation check and a pinch all find one walker adds one), and a checkpoint's
  bytes identical whatever the counters' totals (two hosts at the same state with different totals); the golden encoding (§2.4), **checked against `docs/04-persistent-universe.md` §3** (finding r21-9): the golden
  bytes of `canonical_encoding_golden_bytes` and §2.4's fixtures are written from that section's text — the encoding
  version 5, the walker kind and its row grammar (§2.2), the ship's sparse aperture and lift rows with their ordinals
  and the initial-row omission (§2.4), the checkpoint header (`UCN1CP07`) — and the review of PR 2 reads the section
  against them field by field; malformed-field refusals of Walking and the ship rows, the PR 2 walker invariants
  (`pose_epoch ≠ 1`, nonzero `angular`, an `orientation` that disagrees with `facing`) and the global reserves with all
  rows initial (finding r6-8); **a `UC_CREATE` with F4's `[0, 0, 1, 2³⁰]`** — `facing` 0, the identity published and restored, and the all-zero input likewise (finding r8-11); new model-independent cases
  (`walk-*`: flat, stairs, slope, jump, jump-carriage, wall, frame switch, place, door, sensor, lift, ground contact);
  `check_determinism.ps1` equal on both targets; **the floating-point mode** (findings r32-6, r36-a7; within #105's
  merged contract, which exempts `uc_get_api`, makes detection best effort and puts establishing the mode on the
  caller): **refusal** in ucsim's own unit tests through #105's test-only substitute for the MXCSR read
  (`fpmode::fake::Scope`; the register is never written, so no Rust code runs in another mode) set to FTZ | DAZ |
  round-toward-zero — `UC_WALK`, `UC_DOOR_ORDER` and `UC_LIFT_CALL` submissions, a step with a walker and a moving lift,
  and a v7 `uc_restore`, each `UC_BAD_FP_MODE` with the state, the publication and every output byte-equal to before,
  while `uc_get_api` still negotiates; **the real tick under the C++ scope** — a game automation test whose thread sets
  FTZ | DAZ | round-toward-zero with raised exception flags, then drives a walker tick (a cast, a landing, a door and a
  lift step) and a restored tick through `UCSim::Call` only: the state hash and publications bit-equal to a default-mode
  run, and the caller's MXCSR, flags included, restored exactly after every call; no test calls the library raw in
  another mode (a precondition violation the contract does not define); and the §3.2 door witness's
  binary32 product computed by the writer under the checked nearest-even mode (60 ticks); **capability negotiation**
  (finding r36-a1): PR 2's `uc_get_api` mask equals #105's mask (`UC_CAP_FP_MODE` and the earlier bits) plus
  `UC_CAP_WALK` = 131,072, with 262,144 clear; a client of PR 2 negotiating against a #105-only library (bit 16 set, bit
  17 clear) finds no walking and refuses to create a walker; the capability constants are pairwise disjoint (a const
  assertion in `records.rs` and `ucsim.h`); `UcLiftState` and `UcAperture` layout asserts at their `u64`
  generations (finding r7-14).
- **The frozen corpus across encoding 5** (finding r7-15; F6's pattern, WP-F6 §12 "The frozen baselines"). Equal
  hashes on both targets after regenerating expectations would let one regression pass on both, so PR 2:
  - adds a **test-only encoding-4 projection** (`uc_rules::encoding::project_v4`, `#[cfg(any(test, feature =
    "rebaseline"))]`): it decodes an encoding-5 registry, **asserts the F8 rows are the created ones** — no walker
    entity, every ship's sparse aperture and lift lists empty (every row initial) — and writes the encoding-4 layout
    without them; any field PR 2 adds to the witness row is removed the same way after the same assertion. F6's gate
    composes it with its `project_v3`, so F5's and F6's frozen comparisons keep running unchanged;
  - **classifies every case**: `NEW_IN_F8` lists the `walk-*` cases (asserted present in the corpus and absent from
    every frozen file); `CHANGED_BY_F8` lists each earlier case that PR 2 changes on purpose, with its reason — a body in
    a ship frame whose fixture's `interior` grid now gives gravity (§5.1); the gate asserts each listed case **does**
    differ, so the list is exact, and that no case is skipped by not being found. The fixtures' new sections and digests
    are already PR 1's (§10 PR 1), so PR 2 compares against PR 1's merged run, and `CHANGED_BY_F8` may be empty;
  - **freezes PR 1's merged run** (encoding 4; `corpus/baselines/f8-pr1-reference.json` and `-substitute.json`, by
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
| Capsule reading | radius `size[0]`, half-segment `size[2]`, centre `heightCollider`; extents in record order; `size[1]`, `pivot`, `groundContactEps` unused | names **Sourced** (`sub_145b86550`, `sub_145a0aa40`); reading **Declared** | adopt; revisit on an in-game capture |
| Leg gap and steps | the climb beyond the support's own transport — from the transported starting feet to the probe's actual contact point — at most `g_s = g + 0.25 mm`, `g = hc − h − r` (590.25 / 350.25 mm; the 0.25 mm the touching rule lets the body reach, so stepping and blocking agree, r15-2); a grounded edge hit that is a possible step first tries the step-up (rise as far as clear up to `g_s`, advance, settle), every leg an ordinary sweep with the touching rule against Phase A's geometry (the legs outside the slide's path bound, each bounded by itself; a successful settle the tick's ground step, r27-5) — static geometry at its end pose, the support's carriage at its end offset, every other carriage as its whole swept volume for the tick — and the settled pose's commit check the final check (r17-4, r26-9), the hit's contact point member-local and carried to the end pose (r19-4), the settle up or down, at the advance's end and then where the advance first enters the blocking tread's footprint (r19-3) — the tread gathered in its own tread box, connected within it, and the entry rounded to the lattice by F8-21 (r21-6) — committed only onto that edge's own tread (r16-1, r17-2–r17-4, r18-3–r18-5); the probe sampled once a tick at the committed feet, the walker standing on the support it selects, so a tread the body passes over that neither endpoint probe selects is passed at the support's height, whatever the tick's travel (377.78 mm on the Player's first grounded tick after a 100 m/s landing) (r21-7, r22-4); under the grounded law the support's transport swept first and stopped at the skin by newly met geometry (the rider lagging its support, r26-1), then the walker's own move kept on the support plane by an equality face, every contact with its full normal (r22-1); no member pushes the walker (r26); feet at the support plane's height at the committed feet, clamped to the contact and the span; swept vertical adjustment; an obstructed step-up blocked at `f₁`, the end of a clear sweep, with no rollback; the step measured beyond the walker's own slope — from the support's surface under the contact, a coplanar triangle passing (r13-3); under the grounded law the slide confined to the support plane, so a riser the body meets blocks (r13-1); a downward-adjustment obstruction a support only if it passes the step test, else the walker held above its candidate (r12-1) | **Declared** | pending owner Q3 (feel) |
| Ground probe | sphere of radius `min(spread) ÷ 2` (spread ≥ 125 mm), cast through its own reduced feature set — two offset faces, three edge cylinders, three vertex spheres (r21-8) — swept once from `max(f_s, f₁) + g + 1 mm` (`f_s` the transported start when grounded) to `f₁ − g` (grounded) or `f₁` (airborne, whatever `vel_z`); multi-hit, refused groups passed over; a moving support always inside the span by the cross-section rule; candidates decided per triangle (walkable and within the step limit, or crossed: the plane facing up at both poses, the feet crossing it relative to its start and end poses, within 1 mm), the support the passing triangle least by `(member, object, endpoint, triangle)`, which supplies `c_z` and the plane; contacts stably sorted and grouped against each group's anchor (r12-8); start contacts kept at `t = 0` and decided by the same tests (r12-2) | **Declared** | adopt |
| Walkable slope | the actor's `maxClimbAngle` per triangle, binary64 against the cosine under the tolerance contract, decided per query from the triangle's own normal with no stored per-actor table (r13-9), against the walker frame's up carried at full binary64 precision from the links' canonical quaternions, never the ppm capsule axis, with one comparison at selection, revalidation and restore (r33-2); `minFallAngle`, `minSlideAngle` unused | value **Sourced** (`sub_145b7d3b0`); test **Declared** | adopt |
| Velocity law | support (with its endpoint) revalidated each tick, and a restored support only on a `Deck` or `Hull` object, never `Grid` (r38-a4), its `support_vel` exactly the transport where that is structurally known — zero on the walker's own frame's fixed geometry, the lift's `disp` on its own ship's carriage (r39-a3); the inertia step rounded half away from zero (r29-k4); every newly recorded support's transport within `V_sup`, else airborne with no support (r29-k2); a stance change re-probing the support with the new stance whenever the walker is grounded after the ground step, a landing tick included, before `grounded` is published (r29-4, r30-5); a grounded tangent velocity over the ±100 m/s limits fitted along the slope by reducing the support-relative horizontal speed, at a landing and in a grounded move (r24-4); grounded exponential approach at `inertiaAccel`/`inertia` (50/s; admitted 25–60/s) relative to the stored support velocity, then this tick's support velocity added; jump inherits it; gravity from the next tick; airborne gravity only (`airControl`, `airResistance` admitted only at 0), also on support loss and `g_z ≥ 0`; `|v_des| ≤ s (1 + 10⁻⁶)`; ±100 m/s saturation | rates **Sourced**; law **Declared**; the grounded tangent velocity carries the support plane's rise and is stored, so the move follows the plane, horizontal gait speed holds on slopes (r12-4) and release keeps the slope's velocity (r13-2) | pending owner Q3 |
| Gaits and scales | six gaits, default `FastRun`; a gait's v-units 60 × its µm/s, exact (r29-k8); direction classes; zero-speed fallback; slope scale 0 required | values **Sourced**; selection **Declared** | adopt |
| Jump | `√(2 |g_z| jumpHeight)`, sequence-consumed, Stand or Crouch, `g_z < 0`, not on the tick after a relocation | height **Sourced**; law **Declared** | adopt |
| Contact rules | 1 mm skin backed off along the normal's projection; 4 slide iterations; a refused carry stops the move; penetrated triangles (deeper than 0.5 mm) left out, touching ones block an inward displacement beyond the clearance available (down to `r − 0.25 mm`), neither swept; **the tolerance contract in distances** (binary64 with a proved distance error below 10⁻⁵ mm, features inflated by `δ_h` = 10⁻³ mm, a hit required at `r` and forbidden beyond `r + 2δ_h`; the reported time by a 48-step bracket on distances, never by the root formula); **every committed pose re-checked** as the next tick classifies it, the last clear pose as the fallback (F4's rule); **riders transported, moving members obstacles, no pushes** (r26): under the grounded law the support's transport swept first against everything outside the support's rigid part (a carriage support's carriage, or a non-carriage support's member less its carriages; every other carriage an obstacle, r28-3) and stopped at the skin by newly met geometry, the rider then lagging its support (r26-1); the support-relative velocity Phase A's own variable, finalised with the achieved transport on every Phase A exit (r28-1); an adjustment obstruction recorded as a support only if it is a physical triangle at its end pose, a transient prism face only holding the walker (r28-2), the support chosen among the physical triangles within `r + 2δ_h` at the reported hit pose, the backed-off feet committed (r29-3, r30-3); the support's rigid part every part of its member sharing its step this tick — fixed geometry and parked carriages for a fixed or parked support, carriages stepping alike for a moving one (r29-2, r30-4); a ship's `Hull` an obstacle for every query whose capsule may reach outside the union of its grid objects — the axis not inside at the start, or a cast of the capsule inflated to `r + 2δ_h` meeting a grid triangle — over the whole path, so no exterior hull is first met touching or penetrated (r29-1, r30-1, r31-1, r31-2), both parts on the query's own axis, the ship-upright axis for membership only (r33-3); a candidate support passing only with its transport within `V_sup`, so a fast deck never masks a valid one (r31-4); the support-plane equality held as `|h(x′) − h(d)| ≤ 2` for every non-zero response, `x′ = 0` only the explicit blocked response, the fallback direction kept in the plane (r29-k3); allowances converted once to the response's units, `⌊a × 3,600,000⌋` (r29-k5); the walker's own move against static geometry and quasi-static ships at their end poses, the support's carriage at its end offset and every other carriage as its whole swept volume for the tick (prism boundaries through the narrow phase; the capsule wider than any carriage step), so the walker never enters space a carriage occupies at any time in the tick (r26-2); a carriage that reaches a walker anyway overlapped and counted in `walk_overlaps`, the walker not displaced, leaving by the start-penetration rule; each stage's start classified against the geometry it sweeps — the transport's at the starting feet without the rider's own carriage, Phase A's at the feet the transport reached (r27-1); the velocity solved support-relative and recomposed with the achieved transport, the per-axis limits on the recomposed velocity (r27-2); the vertical adjustment, a move, against the swept volumes too (r27-3); prism faces keyed by a transient face ordinal (start cap, end cap — the physical triangle — and six side triangles on a fixed diagonal; face `1` alone at zero travel), the overlap set holding faces (r27-6); ships quasi-static at their end-of-tick pose; every carriage at its row's offsets; one bounded problem, every constraint frozen — contact constraints, the support-plane equality under the grounded law, the per-axis velocity limits — one feasibility predicate `F` — the member-frame lattice check against every original constraint, the support-plane equality within its lattice tolerance, the velocity limits — deciding ranking, convergence and the fallback, continuous face solutions over a working set of at most four only proposing, at most 32 rounds, no plane merging, `x′ = 0` the last response, never a pinch (r17-6, r18-2, r20-1, r20-3); the contact predicate `−dot(y, n_j) ≤ a_j` defined once and used by the touching rule, the response and `F` on the carried lattice value (r21-1); the working set's other candidates tried before the fallback (r21-2); the limit faces working-set members like the contacts, one fallback direction (r21-5); at most `424 c_F + 1,920` checks a solve and 8 solves a tick; the walker's ordinary slide segments at most `|d₀| + 280` s-units, the splits counted (r22-3), a step-up's legs bounded each by itself and its settle the tick's ground step (r27-5); checked in each member's own frame through F4's integer carry with an outward fallback that keeps tangential travel (r19-2), candidates ranked by that strict check (r19-1), rounded to the first lattice point the next sweep accepts with zero normal progress allowed (opposing pairs within 3 s-units, away from the nearer; r11-4, r12-5, r13-5), the start classification run before the zero-motion stop (r12-6), everything after the slide against end-of-tick geometry; a sustained ceiling pinch passing from transport lag to the deck reaching the body to support loss (r24-3, r25-5); an aperture endpoint that activates on a walker after its stage 5 (openings are never deferred) counted at activation in `walk_overlaps` and met as a start penetration (the end-of-tick guarantee stated against the collisions stage 5 used); a ship joining a walker's contact set at stage 6 counted on arrival, against the members its last clearance check tested (r23-5, r24-2); `walk_*` counters host diagnostics in walker-ticks, reset by `uc_restore`, not checkpointed (r24-5); the touching allowance clamped at zero, so non-deepening motion is always admitted; the bracket's upper end a verified point (the feature's valid interval, else the whole segment–triangle minimiser, else no hit); one capsule axis per query; retired in round 26 with the pushes: Phase B, the push budget and its slack, the budget ball and its tangency candidates, clamps, the release, closing-carriage priority, push velocity updates and the receding-member lag bound | **Declared** | adopt |
| Locality | every member of every query rejected per axis in exact `i128` before any narrowing (environment by its root AABB, ship by its full contact reach, carriage by its AABB, sensors by the sensor reach), each query by its own swept AABB (the lift's whole leg included; walker-shaped `e_q < 2¹³` mm, the lift's `< 2¹⁹` mm), rebased offsets below `2²⁷` mm | **Declared** | adopt |
| Stage exclusions | F5's and F6's exclusions kept (Transit, settled, `OutOfRange`: no sample or crossing as those packages say; an `OutOfRange` walker skips F8's crossing too); walker crossings after every F5/F6 stage-6 step; F8's interior steps (lifts, sensors, deferrals) run for every live ship | **Declared** | adopt |
| Support transport | the deck point under the feet, one support-local point carried back with the end pose minus the same point carried back with the start pose (rotation included; exactly zero for an unmoved support, r17-7), taken into the support with the start pose's inverse for the starting feet and the end pose's inverse for the committed feet (r18-7), not the instantaneous point velocity; inherited as the velocity on release; a support whose transport exceeds 600,000,000 s-units on any axis in a tick (`V_sup` = 10 m/s, compared in lattice units) is not a support; support cleared at every relocation | **Declared** (F4's link algebra) | adopt |
| Walk input and commands | hold 1–60 as an elapsed timer; fenced by frame, membership, pose epoch; move survives a crossing, facing does not; a restored latch with the walker's pose epoch, a membership never ahead of the walker's and, at equal membership, its frame; §2.3's table, plain `DENIED` results; F1's test-seat commands keep `trusted_ok` | **Declared** | adopt |
| Walker order and authority | walkers after ships and lifts; no walker–walker contact | **Declared** | Phase 2 revisits |
| Walker relocation and membership | point velocity, `angular` 0, facing re-projected, support cleared, one checked increment per relocation; an automatic crossing refused, epoch unchanged, while the destination capsule fails the commit check; entry by axis containment in the closed grid (a local boundary-and-distance query on the axis box expanded by `r + 2E`, then the separate containment and exit thresholds, and a per-object parity ray to the grid's bounds decided exactly in `i128`, each with its own locality box; r16-4, r17-1, r18-1), exit by containment false and axis-to-grid distance `> r`, on the ship's capsule; one ship crossing per tick after F5's; an automatic relocation of a walker grounded at the start of that stage 6 sets `reacquire`, kept through that stage's later relocations and consumed by the next motor tick, so its ground step also accepts the grounded step test against the committed feet, once (r14-5, r15-7) | **Declared** | adopt |
| Ship and environment grid gravity | a ship frame's own nonzero, non-inheriting grid gravity over the whole frame (amends WP-F5 §3.1), skipped for a walker past the exit condition whose exit was refused (gravity follows geometric containment, finding r11-8); an environment's own grid (box or whole frame; spheres refused) for `environment_frames` (amends WP-F4 §6), carried losslessly as the extractor's µm bounds and converted to a `GridRule` by the world section's one function | values **Sourced** (`sub_142785270`, `sub_142987550`; F3's extractor); extent **Declared** | adopt |
| Zero and tilted gravity | `g_z ≥ 0`: the airborne law, no probe; tilted: upright capsule, `g` ignored by the grounded law | **Declared** | adopt (the route's case: Green Glade's exterior frame, outside the Golem) |
| Doors and sensors | `UC_DOOR_ORDER` (24) on the ship's lane with the actor in the payload; exact receipts by F1's one-outstanding-request guarantee, otherwise reconciliation with current state from the publication; one recorded end per door, `target`, written alike by orders, links, the lift and sensors, re-evaluated when it changes (r36-k1: a sensor opens a closed, unlocked door and marks it `by_sensor`, its window's end — the last occupied tick plus the largest exit delay seen, the runtime's `LastInside` and growing `ExitDelay` — closes it if still open; an explicit close takes effect at once, a redundant open changes nothing, a door an order opened while unmarked is never closed by a sensor, while one reopened by an order before its window ends keeps its mark and closes at expiry (r39-a5), a lock gates only the sensor's open); lift-bound apertures by the lift's target only; settled from tick 0; open collision once the clip ends; a close blocks at once unless a walker is in the doorway when it is decided and the collision was open (stages 1, 4, 6); the door role by the runtime's own classification, both branches (a valid door record's transition tag alone, or its open and close tags; else, record or not, the Mannequin Open/Close pair on one fragment; the data predicate across all bound rigs, then a driven joint present on a bound rig; the Golem's entry door included; r14-1, r15-6, r16-6), gear decided first; apertures that are not doors (gear, other) fixed at their initial row; reopening a deferred close keeps the collision open, and a deferred row carries no clip age; equal credits whenever a door's two clocks coincide (r39-a4); door apertures sharing a rig only with non-conflicting scopes and no common driven channel (r40-a5, r41-a1); the unequal-track refusal for every reversible call, a reversible shared clip included (r41-a2); door ticks by the exact ceiling, not the runtime's binary32 frame advance (r40-a6); one effective playback per reversible call, a shared clip whose open and close rates have opposite signs counting as reversible (r39-a2, r40-a2); sensors by capsule AABB against the trigger's enclosing ship-frame AABB (all eight corners), the runtime's window (r36-k1); a sensor riding a lift carriage that opens a free aperture, and a door carried by a carriage that is not its gate, refused by name at prep (r22-5); a door's ticks agreeing across every qualifying rig its clip binds, a mismatch refused by aperture and rig (r22-6), and on a vehicle with a lift its qualifying rigs' origins equal, else refused likewise (r23-4); per rig, the clips one door call plays together (a complete outcome of `PlayFragmentAt`'s scoped options) baked as one combined endpoint with the completion tick of its last relevant clip, the agreement check across alternative complete outcomes only (r33-4); item-port door links carried in the `interior` section and run depth-first in link order after an order with a verb, each target under its own rules (a close deferred by occupancy), each aperture set at most once per order, links acyclic, at most 8 deep, between free doors, none from a sensor-bound source (r33-5); each linked target authorised on its own, a locked target refusing a linked open and stopping its branch, the order's `access` word reserved for Part B (r34-a2); scope components factored, at most 16 options each (r34-a4); a playback tick per end beside the collision's completion tick, settling and the lift reading the playback (r34-k8); a stroke resumed from where the door is (`credit`; r34-k1); the authored initial lock (r34-k9); an end with no playable outcome unreachable, refused on lift-bound doors (r34-k4); root-owned door clips found by either tag array (r34-k10); the collision clock (`ccredit`, completion ticks) kept apart from the playback clock (`credit`), both bounded in every unsettled row, deferred included (r35-a1, r35-k4); a link's at-end and toggle decisions on the target's `target` (r35-a5, r36-k1); an order for the end its aperture already targets applied with only its lock change and no link run, as the runtime's early return (r37-a3); a deferred close holding the interrupted opening's progress, so its cancellation resumes the opening exactly and settles only when both strokes are done (r37-a4); clip-age checks as `k − since` against `duration − credit`, credits bounded first, never a sum that can overflow (r37-a7); sensor expiry on tick `sensor_last + sensor_delay + 1` (r37-k2); a reversible door's tracks ending together, one clip at one rate per outcome and one authored start across qualifying rigs, each refused by name otherwise (r38-a1, -a2, -a3); a door without a record starting at its closed endpoint (r38-a3); the at-end order before the playable check in the command contract too (r38-a7); settling when both the playback and the collision strokes are done, one predicate for the flags, the lift's reads and restore (r36-a3); reversal only for a single-procedural door, every other close played forward from its own clip and a shared clip's close inert when both its signed calls end at the same frame (r36-k2, r40-a2); on a vehicle with a lift, no rig qualifying for two `door` apertures (r36-k5); one authored lock over every qualifying rig, else refused (r35-a7, r35-k3); playback ticks ≤ 600 like completion ticks (r35-a8); call sources identified by entity and interaction, ordered by both (r35-a6); rows reserved at `Create` and the totals recomputed at restore; hangar doors fixed | durations, sensor boxes and delays **Sourced/Read**; timing **Declared** | adopt |
| Lift phase machine and plan | `UC_LIFT_CALL` (25) as a session command; **the runtime's `FSCLift` machine** (r34): Idle, Closing, Waiting, Moving, Opening, Open; a call checked for capacity first, the committed destination queued until its arrival (5 entries in insertion order with source and enqueue tick); no merge and no dwell restart, a queued current stop consumed by the Idle arm (reopening) or the Open arm, before any target — an Opening may become Open with it still queued, the next tick's Open arm removing it (r37-k1) (r34-a3, r34-k6); the target chosen only after the doors have settled closed, among the queued stops other than `at`, nearest ahead by position from the carriage's actual offset else nearest, ties to the first queued, `dir` by position (r34-k2, -k7); Open closing after `OpenWaitTime` and the `QueueWaitTime` batching wait from the oldest request (r34-k7); the close (action 1) only in Opening or Open, the queue unchanged (r32-1, r34-k2); call sources applying their gateway door verbs at the press, one retry of a blocked leg by the queued request's opening verbs, then the leg cancelled (r34-k3), the spent retry remembered by stop through a cancellation until the next departure (`retry_stop`, r36-k3); door-driven phases ending when their doors settle, on the canonical stroke (r34-k1, -k8); an arrival consuming its stop's request (r33-1 follow-up); the shaft doors one aggregate (Blocked over Wait, whatever their order), walkers holding only a departure the doors allow (F8's own; r35-a3, r35-k5); **one arm per lift per tick**, as `FSCLift::Tick`, the between-tick states it leaves accepted at restore (r35-k1); a Moving `dir` always ±1 (r35-k2); the ground contact only for a leg at least 10 mm long that descends in the parent frame, a hit counting only with `n̂ · d̂ ≤ −0.1` (r35-a4); the signed displacement from before and after offsets, stored and published; the ground contact by `contact::box_cast_exact`, **exact integer arithmetic in the ship's frame** (`I384`, widths from the admitted environment extent and F4's carry, r40-a1; the candidate triangles carried by F8-7 and rebased on the box, the leg along one pack axis; entry, exit, the winning axis and the filter all exact, no binary64 path; r39-a1, replacing r36-a6's binary64 slab cast and r37-a1's fallback) (a flush start a start overlap, the exact first contact, the latest entry its normal with fixed tie order), the authored stop kept for a contact at it or within its last 0.1 mm before the 1 mm skin is applied (r36-a6), zero travel arriving on the next tick; a Moving `to_offset` on the closed segment of its leg, more than 1.1 mm short of a shortened leg's stop (r36-a4, r36-k4); a Waiting entered from Idle at `K` restoring with its doors as Idle left them (r36-a2); `dest` and `to_offset` canonical in every phase (r15-9); every stored stop index checked at restore (r34-k5); `disp` exact in Moving from its second tick, zero on the departure tick and in every stationary state, bounded (0, or of `dir`'s sign and at most the plan's final-step bound `max(60v, ⌈span/6000⌉)` s-units) only in an Opening entered at `K` (r37-a6, r38-a5), the gate and `at`'s landing doors settled closed throughout Moving and settled open in Open, `dir = 0` only at the rest stop (r40-a3, r40-a4), the distance-based ramps in WP-P5 §10; `IdlingPeriod` carried unused, the power-down not reproduced (r34-k11); riders by support transport; a moving carriage is an obstacle over its swept volume, never pushes a walker and is never stopped by one (§4.5, r26); gate, landing doors and gateways of one lift disjoint | `MaxSpeed`, `EasingDistance`, `OpenWaitTime`, `QueueWaitTime`, call sources **Sourced**; logic **Read** (`SCLift.cpp`, WP-P5); ground contact **Read**; the walker hold and the stroke **Declared** | adopt |
| Timers | every timed state as start and duration, compared by elapsed ticks; F1's tick counter the only exhaustion | **Declared** | adopt |
| `Place` | a relocation with one increment and a discontinuity | **Declared** | adopt for Phase 1; cheat checks in Phase 3 |
| Prepared start | `player.start_seat` on the primary vehicle (`vehicles[0]`; the pilot placement's where there are placements) (the route migrated so that it is the Golem) resolved at prep by `scenario-start` — the full `Seat` pose id matched exactly once (r14-2), then the initial support query from the authored exit end (stored in µm through the pack, r15-3) (interval `e_z ± g`, anchored groups, horizontal millimetre rounding re-queried before the height and the final checks; r14-6) — to a grounded, clear millimetre pose at the exit end of the attachment's initial state in `player_start`; every first-person scenario has one (`golem_showcase` and `phase1_clearance` migrated); **impl PR 2, note i29**: a `start_seat` starts the player **seated** (prep validates the pose id, a pilot seat, its exit route; no floor required), the strict derivation above only for a `standing` start or a seated start's `exit_witness` (`c2_hangar`); the runtime exit never refused for want of a floor or of gravity — grounded on a floor the support query finds where gravity pulls down, else airborne at the exit end with the exit point's transport velocity (it falls, or drifts at zero gravity); ships placed for walking tests and the contact gate's pose witness by one resting-transform rule from gear supports (r12-3) | **Declared** | adopt |
| Walker admission and reserved capacity | §3.4; 65,536 aperture and 4,096 lift rows reserved at ship `Create` and recomputed at restore | **Declared** | provisional → Phase 3 (as F1's limits) |
| Admission bounds: capsule | radius `[150, 800]` mm, half-segment `[25, 300]` mm, leg gap field `[175, 1,200]` mm, effective in a bundle from 333,334 µm (the cross-section rule, r19-7) | data: Stand 360/150/590, Crouch 370/50/350, Ladder 390, Seated 330 mm (`ActorStanceConfig`); margin ½ to 2 × | **Declared** | adopt for Phase 1 |
| Admission bounds: probe, jump, speeds | spread `[125, 1,000]` mm; `jumpHeight` `[0, 1]` m; gait speeds ≤ 15 m/s; inertia `[25, 60]`/s; `maxClimbAngle` `[20°, 70°]`; the slope rule `r_g sin θ tan θ ≤ g ÷ 2`; the stance clearance rule `(g + r) cos θ ≥ r + 2 mm` (Stand, Crouch: two skins, so a swept landing ends with the feet below the plane) | data: 250 mm, 0.5 m, 7.2 m/s, 50/s, 50° (`Player`); margins ½–4 × | **Declared** | adopt for Phase 1 |
| Admission bounds: lifts and supports | `MaxSpeed` `[0.5, 10]` m/s, acceleration `[0.1, 5]` m/s², ≤ 8 stops, legs ≤ 64 m; `V_sup` 10 m/s; a support step below half the least leg gap | data: the C2 lift 3.5 m/s, 1.2 m/s², 3 stops, 14.15 m (WP-P5); margins about 3–4.5 × | **Declared** | adopt for Phase 1 |
| Admission bounds: extents and speed | vehicle sections ±2¹⁸ mm, environment sections ±2²⁵ mm, triangles ≤ 2²⁰ per vehicle and ≤ 2²⁴ per environment, walkers ±2²² mm of their frame; walker velocity ±100 m/s | measured from the prepared packs (§3.4's table): the C2 52.6 m and 71,293 triangles (re-measured, implementation note i12), the Golem 8.7 m, Green Glade's exterior 9,623 m and 4,730,923 triangles, the Golem's pad 1,106 m from its origin | **Declared** | adopt for Phase 1; a section beyond is reported before PR 2 |
| Admission bounds: sensors and doors | sensor AABB half extents `[50, 24,000]` mm (the enclosing box of all eight corners), exit delay ≤ 120 ticks; door clips ≤ 7,200 ticks, completion and playback alike (r35-a8, impl. i8); lift `IdlingPeriod` ≤ 36,000 ticks (impl. i9) | data: the C2's sensors 1 to 6 m (`offset ± extent`), 0.5 s; the C2's longest door clips 1,000 ticks, `hangar_xltop_001`'s top door 3,000 (archive test) | **Declared** | adopt for Phase 1 |
| Interior and actor wire layout | §3.6: pack v2's bincode (u64 lengths), magnitudes unsigned, absolute positions `i32` mm, relative ones µm, fixed-point rungs, units of F8-1 | **Declared** | adopt; single-section checks in `Section::validate`, cross-section and owner-kind checks (extent by the resolved owner, vehicle-only parts, unique `Seat` references, the carriage AABB over both endpoints) at merge and admission (r12-7, r13-8) |
| Broad phase | median-split BVHs (per section with both aperture endpoints, per carriage translated), 4–8 per leaf, the forest at most `20 N + 32 T` bytes plus each section's decode table `8 (O_s + 1) + 4 ⌈N_s ÷ 16⌉` (i34; empty partitions no tree, small ones one leaf; 104.1 MB for `phase1_clearance`), no spatial partition | **Declared** (outcome-neutral) | adopt |
| ABI v3.4, encoding 5, checkpoint v7 | commands 22, 24, 25 (`UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`), 23 reserved; `UcWalker` 176 B (bytes 68–175 reserved), `UcLiftState` 80 B, `UcAperture` 48 B (generations `u64` on the wire, WP-F1 §3), `UcStatus` 104 B; sparse ship rows with ordinals; `UC_CAP_WALK` = 131,072 (PR 2), `UC_CAP_WALK_GRANTS` = 262,144 reserved (bit 16 is #105's `UC_CAP_FP_MODE`, r36-a1); `RULES_VERSION` 5; F6's event bound unchanged | **Declared** | adopt |
| Rounding | rows F8-1 to F8-13, F8-17, F8-20 and F8-21 (F8-14–16, F8-18 reserved for Part B; F8-19 removed) | **Declared** | adopt |
| Verification | 25 µs p99 per walker-tick | verification only | — |

## 12. What stays Declared (Part A)

| Item | § | Trigger | Consequence | Test (§10) |
|---|---|---|---|---|
| Capsule reading; `size[1]`, `pivot`, `groundContactEps` unused | 3.1.2 | the client reads them otherwise | another capsule or ground tolerance | PR 1 archive; PR 2 stances |
| Step limit on the contact point; feet on the support plane; an obstructed step blocked at `f₁` | 4.6 | the client steps lower; a step under a low ceiling; a support rising under a ceiling | climbs up to 590 mm; a walker that cannot rise onto a step walks on with its feet below it, never into the ceiling | PR 2 steps, blocked |
| Stage exclusions kept; interior steps on every live ship | 4.1 | a ship in Transit or settled; an `OutOfRange` walker | doors and lifts aboard keep timing; the walker does not cross that tick | PR 2 crossings |
| Ground probe sphere, contact groups, pass-over, airborne crossing within 1 mm relative to the support | 4.6 | the client's spread probes differ; a jump beside a ledge | edge and ledge support differ at the margin; no landing above the feet's path | PR 2 ledges, slopes, steps |
| Inertia and jump laws; support revalidation; no air control or drag (refused unless 0); saturation | 4.3, 9.2 | the client's step differs; a long fall; a lost support | acceleration within ~50 ms; 526 mm apex; airborne on support loss; a numeric terminal speed | PR 2 speeds, velocity law, bounds |
| Zero and tilted gravity; the zero-g walker drifts (EVA placeholder; owner 2026-12-03) | 4.8, 8 | a walker airborne where gravity is exactly zero (the canonical value stage 2 hands the motor: a ship frame's grid gravity, F5's body gravity; no threshold) — a seat exit into such a frame, stepping out of the Golem on Green Glade's exterior pad; tilted gravity | it drifts with its exit (or last) velocity — no propulsion, no orientation control — until it re-enters a grid or the EVA work package gives it a moveset (§16; zero-g traversal is §18's); the airborne law is well defined at zero (`vel ← vel + 0`, no probe, no division by `g`); upright capsule | PR 2 gravity, `walk_exit.rs` zero-g drift, the Golem at Green Glade |
| Unarmed stances | 3.1.1 | a drawn weapon | the capsule centre 1.10 m instead of 1.05 m | PR 1 |
| Single session, no walker contact | 2.1, 4.1 | a second session; crowds | nothing is shared; walkers pass through each other | PR 2 corpus |
| Commands by mode | 2.3 | F1's commands on a walker | plain `DENIED`, or `UC_BAD_COMMAND` at a bound admission for the test seat | PR 2 commands |
| Contact rules and the tolerance contract | 4.5, 9.3 | a door closing on a walker; grazing travel; a case within 10⁻⁵ mm of a boundary | never stranded, may pass through what it penetrates; grazing keeps less than 1 mm but never penetrates 0.5 mm; a contact closer than `r + 2δ_h` may or may not stop the walker | PR 2 clearance, narrow phase |
| Moving carriages are obstacles, never pushers | 4.3, 4.5 | a walker beside, not on, a moving carriage; a carriage reaching a walker after a restore, a `Place` or a walk into its path after departure | the walker cannot move into the carriage's swept volume for the tick; one the carriage reaches anyway is overlapped and counted in `walk_overlaps`, not displaced, and leaves by the start-penetration rule; a walker trails a receding carriage (no bound claimed); pushes are §18's Phase 2 follow-up (r26) | PR 2 riders, transport and moving carriages |
| Support transport stopped by geometry | 4.3, 4.5 | a rider whose support carries it toward geometry not moving with the support (a lift rising under a fixed ceiling, a ship's ramp carried toward a hangar wall) | the transport stops at the skin and the rider lags its support; the ground step decides the rest (blocked at `f₁` under an obstruction, counted in `walk_blocked`) (r23-1, r26-1) | PR 2 the stopped transport, the transport swept |
| One height tolerance for stepping and blocking | 4.3, 4.6 | a riser within 0.25 mm above the leg gap | stepped onto, not blocked: the step limit is `g + 0.25 mm` | PR 2 steps |
| The step-up | 4.3 | a grounded walker meeting the edge of a tread it could step onto | one rise (as far as clear, up to `g_s`), advance and settle per tick against end-of-tick geometry, committed only onto the top of the edge that blocked, else nothing of it remains; the blocking tread is what is connected to the edge within the tread box (a tread leaving the box and re-entering counts only in its connected part), and the second settle's feet are the path's first entry rounded to the nearest s-unit (r21-6) | PR 2 steps |
| A tread no endpoint probe selects | 4.3, 4.6 | a tread the body passes over (riser at most `g`) that neither the previous tick's probe nor this tick's selects — the tick's actual travel carries the feet past its selection region (within `√(r_g² − (r_g − h)²)` of its edge for `h < r_g`: 15.78 mm for a 1 mm lip under the Player's probe; `r_g` for a taller tread); the Player's own data reaches it (377.78 mm on the first grounded tick after a 100 m/s landing) | crossed at the support's height, never stepped onto, nothing penetrated (r21-7, r22-4): a 2 mm, 589 mm rail is passed by the landing Player from 180 mm short and at 12 m/s with a 62.5 mm probe, while the 590 mm one is stepped onto and the 591 mm one blocks | PR 2 steps (the three rails, the landing Player, the lip) |
| The support-plane condition | 4.3, 4.5 | a grounded walker against a surface nearly parallel to its support (a ceiling sloping 1:2,000) | the walker's own move never leaves the support plane (full normals, no threshold): it stops where such a surface closes on it; nothing else lifts or lowers it but its support's transport; a rider lifted into a fixed obstruction stands blocked below it, the deck rising past its feet; sustained, the deck then penetrates the body (counted in `walk_overlaps`, possibly with no touching tick before) and, beyond the probe's reach, is no longer a support, and the walker falls through it (r22-1, r23-1, r24-3, r25-5, r26) | PR 2 the support-plane condition, blocked |
| Tangent velocity fitted to the limits | 4.3, 9.2 | a grounded or landing walker whose tangent velocity exceeds 100 m/s on an axis (uphill on a steep slope at speed) | the support-relative horizontal speed is reduced to a neighbouring lattice point whose tangent fits, so the stored, published and relocated velocity stays along the plane (within F8-20's rounding) and the walker is slower along the slope than it came in (r24-4, r25-6) | PR 2 slopes |
| `walk_*` counters are diagnostics | 7.4 | a restore; a long session | counted in walker-ticks, reset to zero by `uc_restore`, not in the checkpoint or the state hash: totals differ between a restored and an uninterrupted host, increments do not (r24-5) | PR 2 ABI |
| Reacquisition after a relocation | 5.2 | a walker supported at a finite edge when it crosses a grid boundary | the next ground step accepts the grounded step test against its carried feet, once; an airborne walker gets only the crossing test | PR 2 crossings |
| Doors without door data | 3.2 | a door the runtime recognises by its Mannequin Open/Close clips (no `SCItemDoorParams`) | its clip played at speed 1; its origin the centre of its closed triangles | PR 1 archive; PR 2 Golem walk-out |
| A ship arriving beside a walker; counted on arrival | 4.1, 4.5 | F6's arrival or an F5 crossing bringing a ship into a walker's contact set at stage 6, its hull overlapping the walker outside its grid — also after the walker's own crossing in that stage (compared with the members its last clearance check tested, r24-2) | the walker is not moved; counted in `walk_overlaps` on the arrival tick and met as a start penetration from the next tick, so it walks out (r23-5) | PR 2 relocation and crossings |
| Openings not deferred; activation counted | 4.5, 6.2 | a door opening onto a walker in its swing (a sensor at stage 6, a clip ending) | the open leaf lies through the walker until it walks out; counted in `walk_overlaps` | PR 2 doors |
| Held above a refused step | 4.6 | a body caught on a tread edge the step limit refuses | the walker stands on its lower support with its feet held up to the skin above it, never on the tread; counted in `walk_blocked` | PR 2 steps |
| Start contacts of the probe | 4.6 | a support that moved into the probe's start (a moving slope) | decided by the same per-triangle tests as any contact | PR 2 steps |
| Opposing touching walls | 4.5 | a walker squeezed between antiparallel walls in the lower touching band | zero normal displacement within 3 s-units, never toward the nearer wall; in a narrow wedge zero progress along one wall where needed | PR 2 clearance |
| Grounded move along the support plane | 4.3 | a walker on a slope; leaving one | horizontal gait speed on slopes, uphill and down; the rise saturates with the velocity; on release the walker keeps the slope's vertical velocity; on a slope the body blocks some risers lower than `g` | PR 2 slopes |
| Admission bounds from the data with a margin | 3.4 | content beyond a bound (a faster lift, a bigger ship, a smaller capsule) | refused by name at session creation; raised by a register change with its data | PR 1 admission |
| Supports faster than 10 m/s are not supports | 4.6 | a walker on a ship in flight, a fast lift | the walker floats free of it (the airborne law) | PR 2 support transport |
| Failed carries stop the move | 4.4, 4.6 | a link refusing a carry | the walker stands still that tick | PR 2 relocation |
| Support cleared at relocation | 5.2 | every crossing | one airborne tick; no jump on that tick | PR 2 velocity law, relocation |
| Grid hysteresis | 5.2 | a walker within `r` outside the grid | keeps its membership | PR 2 crossings |
| Gravity during a refused exit | 5.1 | an exit refused for velocity, destination clearance or a link | the walker keeps its ship membership but takes the parent's gravity; it may stay a member indefinitely off a ship moving faster than 100 m/s | PR 2 gravity |
| Latched move across a crossing | 4.2, 5.4 | every ramp crossing | up to 6 ticks with the carried facing | PR 2 |
| Door timing; deferred close; sensors by AABB; hangar doors fixed; strokes by ticks | 6.2 | a door mid-clip; a walker in a closing doorway; a capsule near a sensor corner; a rotated trigger; a two-clip door reversed mid-stroke | closed while moving; a close waits for the doorway; a sensor may trigger early by the capsule's AABB and by the enclosing AABB of a rotated trigger (r11-9); a reversed two-clip door resumes at the proportional point of its new stroke, where the runtime resumes at the nearest frame by pose (r34-k1), and settles — for the lift too — only when both its playback and its collision strokes are done, so after an asymmetric reversal a lift may wait a few ticks past the runtime's playback-only settling (r36-a3) | PR 2 doors, lifts |
| Sensors and door origins fixed in the ship frame; one timing and one origin per aperture | 3.2, 6.2, 6.3 | content with a proximity sensor on a lift carriage opening a free door, a free door or gateway carried by a carriage, a door clip bound to rigs of different `DoorAnimationSpeed`, or, on a vehicle with a lift, to rigs at different origins; on a vehicle with a lift, two `door` apertures sharing a qualifying rig (r36-k5); a reversible door with unequal track ends, an outcome starting one clip at two rates, or qualifying rigs authored at opposite starts (r38-a1, -a2, -a3); a reversible call with outcomes that are not one effective playback (r39-a2); two `door` apertures of one rig with conflicting scopes or a common driven channel (r40-a5, r41-a1) | refused by name at prep (sensor, door, lift; aperture and rigs with their ticks or origins; r23-4); none in the prepared scenarios (the C2's eight sensors are in their containers and its lift carries only its gate; the Golem has no sensor or lift, and its seven root-owned apertures share a rig on a vehicle without a lift; the C2 has no shared rig; no door clip of either ship has unequal track ends, no clip is shared by two options of one fragment and tag set, and no door record of either is authored open; every door call of both has one outcome per rig; the Golem's root-rig apertures each have their own scope); a later package carries the owner and stage offset if content needs it (r22-5, r22-6) | PR 1 writer and admission; PR 2 sensors |
| Linked doors run on orders, once per aperture | 3.2, 6.2 | a link whose source a sensor opens; one order reaching a target by two paths with different verbs or a toggle | a sensor-bound link source is refused at prep (any in the prepared scenarios reported before PR 1 merges); the target is set once per order, where the runtime would set it again; the archive test lists every target reached by two paths (r33-5) | PR 1 writer and admission; PR 2 the C2's front hatch |
| A door's completion tick from its relevant clips | 3.2 | a clip the door call plays together with its leaves that moves none of the aperture's objects and outlasts them | the aperture's collision opens when its last relevant clip ends, not when that clip ends (r33-4) | PR 1 complete outcomes |
| Lift machine: no power-down, walkers hold the departure; a moving carriage never pushes, never stops | 6.3, 4.5 | an idle lift past `IdlingPeriod`; a walker in the path or the gate; a walker entering a moving carriage's path; a call refused for capacity | no `PowerUp`/`PowerDown` event (no door, carriage or request changes); departure waits for a clear path where the runtime would not look; a refused call opens no gateway; a walker that enters a moving carriage's path is overlapped and counted, not pushed (r26, r34-k11) | PR 2 lifts |
| The ground contact in the parent frame | 6.3 | a ship whose parent frame is not the runtime's world (a body frame, a ship carried by another) | "downward" is the parent frame's −Z, where the runtime reads its world's; identical in a hangar, the only place Phase 1 uses the ground stop (r35-a4) | PR 2 ground contact |
| A shared-clip generic door's close is inert | 3.2, 6.2 | a door without a single-procedural record (a generic `Open`/`Close` door, or a two-clip record) whose one clip carries both its open and close tags and whose open and close composed rates have the **same sign**, so both calls end at the same frame (opposite signs close it like a reversible door; the Golem's shared clips open at `+1` and close at `−1`; r40-a2) | the runtime plays its close forward and records the door closed while its pose stays (or ends) open; F8 marks the close unplayable: a close order is `DENIED` and the door stays open, the same geometry at every tick when the two rates have equal magnitude (with unequal ones, a close ordered mid-stroke finishes the stroke at the close's speed in the runtime and at the open's in F8: tick 45 against tick 60 for a 60-frame stroke at 60 fps opened at `−1`, closed at `−2` after 30 ticks; r41-a3), while the runtime's recorded end, and so its later toggles, links and sensor reopens, differ; such a door cannot be lift-bound or sensor-bound (refused by name); the archive test lists every one in the prepared scenarios (r36-k2) | PR 1 close modes; PR 2 inert shared-clip closes and the inert close's timing |
| A door without a record starts at its closed endpoint | 3.2, 6.2 | a door without `SCItemDoorParams` (the runtime's generic `Open`/`Close` door, such as the Golem's root-owned doors and panels) whose rig's bind pose differs from its baked closed endpoint | the runtime leaves it at its bind pose until its first order (`ApplyDoorRestPoses`, `SCExploration.cpp:212`; since WP-F2 one that closes in reverse is posed at its closed endpoint); F8's initial row puts its closed-endpoint collision in force from tick 0, so until that order (and in the prepared-start check) a walker meets the endpoint's triangles, not the bind pose's; the archive test prints each such door's largest deviation and reports one above 1 mm before PR 1 merges (r38-a3) | PR 1 one authored start; PR 2 doors |
| The lift box cast's acceptance and the skin | 6.3, 9.1 | a surface touching the carriage box where it stands; an edge-on contact or an exact tie between axes; any ground contact | a flush start is a start overlap and is passed, where the runtime's physics engine classifies initial overlap by its own inflation; the cast is exact on triangles carried into the ship's frame to the s-unit; an edge contact's normal is the latest separating axis (ties by F8's fixed order), not the engine's; the leg stops 1 mm of travel (the skin) short of the contact, where the runtime's ends at it, which separates the carriage from the contact by only `b · |n̂ · d̂|` (0.1 mm at the steepest counted incidence; less within the skin, where the leg clamps at its start and keeps its positive starting distance; r37-a5, r38-a6, r39-a1) — after the runtime's own 0.1 mm endpoint rule, which F8 applies first (r36-a6) | PR 2 ground contact (the box cast's contract) |
| Played body-clip ticks by the exact rule | 3.3 | any played ladder or seat clip whose duration at its speed is a whole number of ticks or close to one | F8 ends it on tick `⌈60 D ÷ s⌉`; the runtime accumulates a binary32 clock frame by frame and ends it a frame later at exact boundaries (a one-second clip on frames 61 and 121 at speeds 1 and 0.5 at fixed 60 Hz frames), and at a variable frame rate wherever its frames fall (r37-a2) | PR 1 played clip durations |
| Door ticks by the exact rule | 3.2 | any door clip whose duration at its composed rate falls near a whole number of ticks | F8 ends it on tick `⌈60 × LastFrame ÷ (fps × |rate|)⌉`; the runtime advances a double playhead by a binary32 `DeltaSeconds × Fps × Speed` and can end a frame earlier or later (`LastFrame` 12, 25 fps, `0.9f`: frame 32 against F8's tick 33), and at a variable frame rate wherever its frames fall; a lift waiting on the door sees it settled on F8's tick (r40-a6) | PR 2 door ticks against the frame advance |
| Prepared start from a seat at its initial attachment state; seated by default (note i29) | 8 | a scenario wanting a hangar waypoint; a seat whose exit end has no floor of its own vehicle (the Golem) | not available (a seat only); the player starts seated, its exit's floor decided at runtime | PR 2 start |
| A seat exit is never refused for want of a floor or of gravity (owner, 2026-12-03; note i29) | 8 | a player leaving a seat over nothing (a ship hovering, an exit over a gap) or where gravity is zero | the walker is created at the exit end with the exit point's transport velocity: it falls under its frame's gravity ("that is on the player") or drifts at zero gravity; refused only for the seat's data, a pose or velocity a walker cannot hold, a vertical exit axis, or a blocked exit (Part B's SeatHold) | PR 2 `walk_exit.rs` |
| A zero-g seat exit uses the gravity route's exit pose (coordinator, 2026-12-03, from the EVA research) | 8, 3.2 | a seat exit where gravity is zero, on a vehicle whose data has a zero-g-only entrance (the Golem's `PilotSeatEVA`, exit clip `cockpit_pilot_nopedals_exit_forwards_combat_zerog_sq_01`; the runtime picks it in space, `SCSeatRuntime.cpp` `IsSpace()`) | the exit pose comes from the packed gravity route (implementation note i14: seat rows carry the gravity entrance only), so it can differ from the runtime's zero-g clip; reserved for the EVA work package, which indexes `male_v7/zero_gravity.dba` and packs the zero-g route (§16 B1) | PR 2 `walk_exit.rs` zero-g drift |
| Gridless showcase hangars: zero gravity (implementation note i6; amended by i29) | 3.2, 5.1 | `c2_hangar` and `golem_showcase`, whose hangars (`hangar_xltop_001`, `hangar_smltop_001`) have no physics grid on LIVE 4.10.2 | their interiors carry the doors and lifts as written; a walker there (a seat exit onto the hangar floor, a `UC_CREATE`) is created and, the hangar frame's gravity being exactly zero, drifts with its velocity (the zero-g ruling of 2026-12-03, note i29; no creation is refused for want of gravity); F8's grounded walking and lift exits are met in the prepared route and clearance scenarios, whose hangars have grids; F8 invents no gravity | PR 2 walker creation, `walk_exit.rs` zero-g drift |
| Seat and ladder writer readings (implementation note i14) | 3.2, 3.3 | a player body of the other gender; a seat whose only route needs zero g; a clip whose root motion the exporter does not carry | the clips are the male player body's (the player class is not gendered); a seat's row is its first supported gravity entrance (see the [seat route rules](../pu/simulation-pack.md#seat-routes)); a root delta is `t = q_s⁻¹ (p_e − p_s)`, `r = q_s⁻¹ q_e` in the clip's native axes, mapped to the pack basis `(y, x, z)`, and a seat's exit end is composed on its `Seat` pose's axes; a ladder action missing for one of §3.6's nine clips is refused by name. The writer omits seats missing a supported gravity entrance, a required body action or a required rig animation (an authored `Select` or `Deselect` that plays nothing is complete: the Gladius's, impl. i11). `scviewer sim-pack` prints each omitted pose id and reason, with a separate notice when the vehicle pack has no usable seats | PR 1 archive; Part B |
| An environment door one row cannot represent is `other` (implementation notes i15, i16, i18, i19) | 3.2, 6.2 | differing runtime outcomes, an interaction with no aperture, incompatible shared rig or collision, or a channel whose endpoint depends on an earlier action (see [door baking](../pu/simulation-pack.md#contact-sources)) | written `other` and fixed at its initial row, as every environment door is in Phase 1; listed by the archive test | PR 1 archive |
| Unused fields (`Mass`, `maxVelGround`, `timeImpulseRecover`, `minFallAngle`, `minSlideAngle`, `size[1]`, `pivot`, `groundContactEps`, `IdlingPeriod`) | 3.1, 3.2, 6.3 | a later package needs them | carried and validated, no effect | PR 1 archive |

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
| 1 | `docs/pu/simulation-pack.md` | kinds 7 `actor` and 8 `interior` (vehicles and environments; the door links part included, finding r33-5); requirements; `actor-pack` |
| 1 | `WP-F0-phase1-plan.md` "Required sections", row F8 | a ship and an environment require `interior`, a walker `actor` |
| 1 | `WP-F4-flight-rules.md` §6 (the environment-frame fallback) | `environment_frames` gives each environment frame its `interior` grid |
| 1 | `ucsim` built-in fixtures (`toy.rs`) and `uc-conformance` corpus inputs | the fixtures gain their `interior` sections, the world toy's pinned digest updated, the existing corpus compared with F6's frozen witnesses (§10 PR 1; finding r8-15) |
| 1 | Tests that assemble a bundle or a prepared record (`scviewer-core/tests/terrain_mesh.rs`, `scenario_verify_tests.rs`, `UCScenarioTests.cpp`, `SCPrepareDeepTests.cpp`) | inputs from `scenario_verify::bundle_inputs` and the writer's rule, the actor and `interior` inputs included; the terrain identity witness tightened to the changed vehicle section (§10 PR 1; finding r10-12) |
| 1 | `WP-F10-scenario.md` (prep, the game's record check `FUCPrepared::Problem`, the deep check, `scenario-verify`) and `uc_rules::content`'s admission contract | a bundle for every scenario, a world only when defined; the actor pack recorded and its digest last among the bundle's ordered inputs; environment inputs of `environment` + `interior`; vehicle inputs with `interior`; one `actor`; placement checks only with a world; an `interior` keyed to a vehicle or an environment; the production-path acceptance (§3.5) |
| 1–2 | `docs/04-persistent-universe.md` §4 | each PR's rows of §11 |
| 2 | `WP-F1-entity-registry.md` §1, §3, §4 | `Kind::Walker`; encoding 5 with sparse, ordinal-keyed ship rows, checkpoint v7; ABI v3.4 (`UC_CAP_WALK`, `UC_WALK`, `UC_DOOR_ORDER`, `UC_LIFT_CALL`, command 23 and `UC_CAP_WALK_GRANTS` reserved, the walker create, `UcWalker`, `UcLiftState`, `UcAperture`, `UcStatus`); the commands table |
| 2 | `WP-F5-gravity-atmosphere.md` §3.1 | the ship-frame grid row |
| 2 | `WP-F6-quantum-leg.md` §12 (the frozen baselines) and `uc-conformance/src/rebaseline.rs` | the frozen comparisons go through `project_v4` then `project_v3`; F8's cases classified (`NEW_IN_F8`, `CHANGED_BY_F8`); as §10 says (finding r18-8): **PR 1** checks its fixture migration against **F6's** frozen witnesses (every case byte-equal, the changed digests the only classified changes); **PR 2** freezes **merged F8 PR 1** as `f8-pr1-reference.json` and `f8-pr1-substitute.json` and compares its encoding-4 projection against them under both flight models |
| 2 | `WP-F10-scenario.md` (definition and prepared record; its deep-refusal tests: the wrong-environment and wrong-vehicle-level cases run on `phase1_clearance`, each asserted to have executed, finding r22-7) | `player.start_seat` on the primary vehicle, `player_start` (`vehicle_index` 0, seat, feet, facing), `scenario-start`; the game's record check and the deep check require and re-derive it; `phase1_route` migrated to the flight scenario (the Golem as `vehicle` and only, pilot placement, `start_environment` 0, Lorville's pad free) and today's definition kept as `phase1_clearance` (§8); every first-person definition requires `start_seat` (`golem_showcase` and `phase1_clearance` migrated; finding r10-13); the presence rule at source load on the effective camera, the seat resolved at prep and in the deep check, the seat identity compared shallowly (finding r11-10); the terrain level scoped by scenario, `TerrainLevelPath(scenario, frame, texels)`, the stamp's bundle-digest check unchanged (finding r11-1) |
| 2 | `WP-F7` (clearance runs), `WP-F11` (the flight) and `scripts/contact_gate.ps1` | F7's clearance runs use `phase1_clearance`; F11 flies the migrated `phase1_route` to a free Lorville pad; the contact gate takes `-Vehicle <record>` (with `-Placement` or `-Environment` when that vehicle has several placements) instead of following the pilot, and passes the selection to the PIE gate (`UCContactGateTests.cpp`: `-UCContactVehicle=`, `-UCContactPlacement=`, the selected entry's level and digests verified, the probed actor's placement binding and pad pose checked) (§8; findings r9-2, r9-3, r10-11, r11-11) |
| 2 | `docs/04-persistent-universe.md` §2.2 | walking is the Rust motor (the game's switch is PR 4's, §16) |
| 2 | `WP-F1-entity-registry.md` §4's commands table | `UC_LIFT_CALL`'s payload gains `action u32` at 16 (0 call, 1 close, others reserved; finding r32-1) and `source u32` at 20 (finding r34-k3); `UC_DOOR_ORDER`'s gains `access u32` at 16 (reserved, 0; finding r34-a2) |
| 2 | `docs/04-persistent-universe.md` §3 (the registry encoding, the canonical specification of the hashed bytes, WP-F1 §4; finding r21-9) | encoding version 5 and checkpoint v7 (`UCN1CP07`) after F6's 4 and v6; the entity kind walker (3) and its row after the common fields — §2.2's grammar in its order (`mode`, `stance`, `facing`, `grounded`, `pose_epoch`, `jump_seq`, `discontinuity`, `transition_seq`, `reacquire`, then the tagged support with `support_vel`, the tagged input latch with its fences, and Part B's four reserved tags); a ship row's sparse aperture and lift lists after F6's quantum state (a `u32` count, entries `ordinal u32` then the fields in §6.2's and §6.3's order, strictly increasing ordinals, initial rows omitted); restore's added checks (§2.4: the walker invariants, the sparse-row rules, the recomputed reserves); the golden bytes and §2.4's fixtures written from this text (§10) |
| 1 | `WP-F0-phase1-plan.md` (F8's row and the waves) | F8 needs F6 for Part A and F9 for Part B; F8 Part A in wave 3 after F6 merges; PR 3 alongside F9, PR 4 after F9 merges (finding r14-8; edited on this branch, F6's branch edits only `docs/02-implementation-plan.md`) |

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
| Encoding tags `ladder`, `remount`, `transition`, `seat` | present, always 0 | their contents: an extension of encoding 5 if every PR 2 checkpoint restores unchanged, else the next free encoding and checkpoint numbers in `docs/pu/allocations.md` §9 (6 and v8 unless WP-F7 PR 2 has merged; then 7 and v9) |
| `pose_epoch`, `transition_seq` | 1 and 0 | advanced by `UC_SEATING` and transitions |
| `UcWalker` bytes 56–63 and 68–175 | zero | `transition_seq`, the ladder, seat and descriptor fields |
| `UcStatus.registrar_skips` | zero | counts skipped registrar reads |
| `UC_CAP_WALK_GRANTS` = 262,144 | reserved, never advertised | advertised by PR 3 |
| Rounding rows F8-14, F8-15, F8-16, F8-18 | reserved | ladder rates, transitions, samples, the dismount composition |
| Actor stance rows Ladder, Seated; `interior` ladders and seats | extracted by PR 1 | used; Part B may extend the ladder and seat parts (a new `interior` schema), never what Part A reads |
| The tolerance contract (§4.5, §9.3), locality rejection (§4.4), the walker relocation (§5.2), the timer rule (§6.4) | defined | reused by every Part B query, relocation and timer |
| The motor | runs every walker | runs only walkers in Walking |
| Event bound | unchanged; F8's caller commands within the callers' 128 | one registrar system command per live entity per tick keeps 196,992 (amends WP-F6 §8.1's derivation text). **Open against WP-F7 PR 2**, which plans 459,136 from sources that do not include this one (`docs/pu/allocations.md`, open item 1): the PR that merges second recomputes from the registry's whole source table |
| `UC_POSE` `Use` samples | unchanged | retired under `UC_CAP_WALK_GRANTS` |
| `uc_restore` | offline only | unchanged |

## 16. Requirements and settled decisions

Each area lists what it must achieve and the decisions rounds 1–5 settled, which its design keeps unless a review
finding overturns one.

### B1 — Seats, transitions and pilot gating (PR 3)

**Must achieve.** F0's seat automation: on `phase1_clearance` from the prepared start (the C2 pilot seat; `c2_hangar` creates no walker, implementation note i6), enter the C2's pilot seat, stand up,
regain floor contact; the Golem's pilot seat exit on the route. A pilot flies only while seated.

**Settled.**
- The registrar decides seats and flight control (WP-N5, WP-F4); keys are **F9's** incarnation-keyed seat and
  flight-control resources (WP-F1 §6), with each seat's `Seat` pose ordinal and pilot flag in F9's catalog; F8 defines
  no registrar keys, catalogs or keyed calls. Until F9 merges, PR 3's tests use a test catalog of the same shape (`crates/ucsim/src/registrar_test_catalog.rs`, `#[cfg(test)]`; Dependencies).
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
- **The exit's outcome** (impl PR 2, note i29; owner 2026-12-03): the player may leave a seat at any time; `UC_SEATING`'s
  release creates the walker where `World::seat_exit` puts it (frame, feet, facing, the exit point's transport velocity;
  grounded on a floor the support query finds, else airborne — it falls, or drifts at zero gravity) and is never refused
  for want of a floor or of gravity; only a blocked exit holds (SeatHold). A seated start (§8) begins Seated in its
  `start_seat`.
- **EVA, reserved** (owner's target, 2026-12-03): leaving a seat where gravity is zero should leave the player floating in
  space (EVA). Phase 1's zero-g walker only drifts (§12, Declared); the EVA work package (posing, moveset; research
  started separately by the coordinator) replaces that drift with its own zero-g walker law — the drift is replaced,
  not kept alongside, and no Part A or Part B receipt or state depends on it. The same package packs the seats' zero-g-only
  routes (their clips in `male_v7/zero_gravity.dba`, which PR 1's clip index does not read), replacing §12's "a zero-g
  seat exit uses the gravity route's exit pose".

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

**Must achieve.** F0's "observer within 50 mm" at every display tick of continuous traversal under delivery channel A (finding r12-9) (corridor loop, ramp
switch, lift with the ground stop, ladder, seat, a staircase), and the sample half of "zero stale-epoch applications".

**Settled.** Samples are produced by the host of the walker's session from canonical state, never by Unreal, and are
not canonical; `UcWalkSample` carries frame, membership, pose epoch, tick, position, velocity (mm/s), facing, mode,
stance, grounded, flags and a `seq` that never resets within a session; triggers evaluated independently each tick
(scheduled ≥ 20 Hz, change, support or snap, dead reckoning > 25 mm) with the pre-step sample so any velocity step lies
in one Hermite segment; ≤ 2 per tick; a 32-sample ring per actor in the registrar, cleared at attach; an observer in
the sender's session (Phase 1) with a 200 ms display delay, cubic Hermite, frame conversion by a 64-tick link history,
dead reckoning ≤ 6 ticks, delivery channels A and B; `UC_POSE` `Use` retired. **Which channel gates what** (finding
r12-9, as WP-N4 measured them): **channel A** (delivery 60–140 ms against the 200 ms display buffer) **gates the
50 mm maximum display error** at every display tick of continuous traversal; **channel B** (late delivery, up to
400 ms — longer than the buffer plus six ticks of dead reckoning, so a turn inside that gap can put the display beyond
50 mm before its sample arrives) **gates the stream's correctness**: zero stale-epoch applications, duplicates ignored,
lifetime breaks honoured (no segment across incarnations, late samples of an older one discarded), gaps reported; its
display error is reported, not gated.

**Walker lifetimes in the stream** (finding r11-12; a requirement on PR 3's design, whose wire it leaves to PR 3).
Destroying and re-creating an actor's walker in one attached session restarts its membership and pose epoch at 1, can
put it in the same frame, and leaves the sample `seq` contiguous and the ring uncleared (it clears only at attach), so
nothing in the stream today stops an observer from interpolating between two walkers. Every sample therefore carries
the **walker's incarnation** (its entity generation, `u64` on the wire as WP-F1 §3) or an equivalent explicit lifetime
counter, and the observer treats a change as a **lifetime break**: no Hermite segment, extrapolation or link-history
conversion spans two incarnations; samples of an older incarnation arriving after a newer one's are discarded (counted);
the display snaps to the new walker's first sample. Test: a walker destroyed and re-created at a different position in
the same frame, with a delayed sample from the previous walker delivered after the new one's first — no interpolated
display point between the two positions, the late sample discarded, and the 50 mm measure undisturbed.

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

**Must achieve.** Automation green on `phase1_clearance` from the prepared start, the C2 on its route hangar's pad (door, sensor door, the full `c2-lift.ps1`
sequence ported to the driver, ladder, seat; `c2_hangar`'s hangar has no grid, so it creates no walker, implementation note i6); on `phase1_route`, split by pad as §5.3 (finding r10-4): **at Green
Glade** the prepared start and the departure aboard the Golem (stepping out there floats, asserted), and **the Golem
walk-out at Lorville** onto the hangar floor (after F11's flight to Lorville's free pad, or with the Golem placed there
by the run until F11 lands); **a startup check for every first-person scenario** (finding r10-13): `phase1_route` and
`phase1_clearance` each start with the player seated (note i29) at its record's
`player_start` in the primary vehicle's spawned ship, then leaving the seat — in `phase1_clearance` onto the C2's deck,
grounded, CharacterMovement in `MOVE_None`, and walking under a
scripted input, while **`c2_hangar` and `golem_showcase`**, whose hangars have no grid (implementation note i6),
start seated: the walker leaving the seat is grounded on the ship's own deck under its grid, and one walking out of the
ship's grid into the gridless hangar drifts at zero gravity (§12, note i29; i6's refusal superseded), asserted; 20 ramp crossings with 0 stale
applications, and **at each crossing the observed rear ramp checked against the packed surface the walker crosses**
(finding r33-6): the ramp's presented pose sampled on the walker's first tick on the ramp and on its last, N6's contact
probes on the ramp deck (`v/ramp/open/*`) traced against Unreal's posed ramp and compared with the packed open
endpoint within N6's registered tolerances (2 mm separation, the normal limit), and the ramp's ground stop asserted
never to have fired (no grounded arrival); the observer within 50 mm in the game's session; replay of the session's log reproducing every state
hash; presentation independence (the same command log and hashes at 60 fps, 30 fps, with Unreal's collision and checks
disabled, and with clips at half speed); the registrar hour run in the game — scripted play (the corridor loop, a door
and a lift cycle every minute, the seat every five minutes with renewals) plus a second PIE client attaching and
detaching every ten minutes and a Garage ship re-created every five, `/grants/state` every minute, every count within
its cap at every sample and back at its post-reclamation baseline after each re-creation and reattachment, private bytes
reported (finding r6-15); the driver's game-thread cost ≤ 1 ms p99; the owner walks the C2 (§13 Q3).

**Settled.** PR 4 starts after F9's session content, identity and seat keys merge. An `ISCWalkerDriver` extension point
in the Runtime module (no game dependency) puts CharacterMovement in `MOVE_None` and presents the canonical walker;
the viewer keeps CharacterMovement. **The driver runs in every first-person game scenario**, each of which has a
`player_start` from PR 2 (§8: a first-person definition without `start_seat` is refused at source load), so no game
scenario starts a first-person player without a walker. Unreal sends intents only: one `UC_WALK` per frame (hold 6 ticks; scripted runs
send tick-stamped intents), `MountLadder` on the use key, `Place` for respawns and automation teleports, door orders
and lift calls (`UC_DOOR_ORDER`, `UC_LIFT_CALL`) at once (recovered by §7.3's guarantee: the exact receipt with one request outstanding on the ship lane, else reconciliation with current state), seat claims and releases on the use key. A press on a lift panel or call
button sends `UC_LIFT_CALL` with **that press's call source**, found by the pressed entity's id and the interaction it sends (§3.2, §6.3; findings r34-k3, r35-a6), so the gateways it opens are the
rules'; Ship Link's lift requests are bare calls. **Linked doors' access** (finding r34-a2): PR 4 defines `access` bit 0
of `UC_DOOR_ORDER` — Ship Link's owner override for a locked exterior door used from inside
(`SCShipLinkSubsystem.cpp:13`) — and carries each aperture's door group (exterior, interior, other, as Ship Link
classifies it) in the pack, so the rules authorise every linked target with the runtime's per-door rule; until then a
locked linked target refuses a linked open. The walker is created
by `UC_CREATE` at `player_start` in the ship frame of the primary vehicle's spawned incarnation (`c2_hangar`: its one ship; `phase1_route`: the pilot placement's; tested on both, finding r7-2). Door access applies Ship Link's policy to canonical facts (role, group, cargo flag,
the published `locked`, the walker's published frame) before sending (amends `docs/04-persistent-universe.md` §3);
mapped doors use no registrar write, no post-grant correction and no cargo relock — the cargo job sends explicit
orders; mapped lifts are presented from `UcLiftState` and `UcAperture`; ladders and seats play their clips inside the
published descriptors. **Linked doors** (finding r33-5): for a mapped vehicle the presenter never follows the runtime's
item-port links (`SCExploration.cpp:284`). Every linked leaf, the C2's front doors and front ramp included, is
presented from its own canonical aperture row, which §6.2's links set in the same tick as the source's order, so no
leaf moves without its collision. **The ramp's ground stop** (finding r33-6): the mapped driver presents every
aperture's published endpoint with the runtime's local gangway ground stop (WP-G1, `SCGangwayGround.cpp`) **disabled**,
as N6's endpoint comparison held it off (`viewer/verification/WP-N6.md`, history r1: with the stop on, it caused
disagreements). The presented ramp therefore ends at the endpoint the pack carries, which is the surface the walker
walks on, and no Unreal trace enters canonical state. A ramp whose authored endpoint lies below the ground shows it,
through the ground, until a later package carries the ground stop from pack data (N6's deferral). PR 4 brings this in
as a register row (`docs/04-persistent-universe.md` §4): *Mapped door presentation: the published endpoint, the local
gangway ground stop off; item-port links not followed by the presenter* — **Declared**, adopt for Phase 1, revisited
with the ground stop in pack data. Fall recovery, `FindCapsuleSpot`/`ResolveSpawn` as position sources and the noclip offer are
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
| r11-12 | B3 | Walker re-creation within one attached session: samples carry the walker's incarnation (or an explicit lifetime counter), and the observer never interpolates, extrapolates or converts across a lifetime break and discards an older incarnation's late samples (B3). Test: re-creation at a different position with a delayed sample from the previous walker |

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
- **Pushes by moving members, a named Phase 2 follow-up ("walker pushes")** (removed from F8 in round 26; no F0 check
  needs one: riders are transported by their support, a lift departs only with its path clear and its gate and landing
  doors closed, a closing door waits for its doorway, ships are parked or walked in their own frame, and supports faster
  than 10 m/s carry no walker). Consequence: a walker standing beside, not on, a moving carriage that reaches it —
  after a restore, a `Place`, or a walk into its path after departure — is **overlapped and counted** in
  `walk_overlaps`, **not shoved**, and leaves by the start-penetration rule; a walker trails a receding carriage by its
  swept volume. The follow-up must carry rounds 22–26's lessons: a push must never lend lift to the walker's own move or
  to another member, must be resolved against the whole pushing member, must account for partial advances and their
  rollback, must leave the stored velocity defined, and must keep every non-carriage triangle unpenetrated (review r26's
  findings 2–8). **Its planned basis is AVBD** (Augmented Vertex Block Descent, SIGGRAPH 2025), which the owner chose
  for dynamic bodies, walker pushes included (decision D22, `docs/04-persistent-universe.md` §8, merged as #104):
  the walker enters the AVBD solve as a **kinematic body** — its own move and its support's transport prescribed by
  this motor — so moving members' contacts with it are posed in one solver of contact constraints, and the follow-up
  defines how their result feeds back into the walker's next motion, rather than adding a push rule to the motor.
- Walker–walker contact, on-foot combat, armed stances, prone, swimming, zero-g traversal and EVA, mantling and ledges,
  sliding, fall damage.
- Walking on terrain or a city, hangar → body walking, the hangar's ship and personnel elevators, hangar doors in the
  rules; hangar-waypoint starts.
- Witnessing and server replay of walkers (Phase 3); cheat checks on `Place`.
- Ladder jump-off, slide and mid-ladder exit; the old runtime's Unreal re-placement of a blocked dismount; lift bends;
  carriage grids; the lift's `IdlingPeriod` power-down events (the batching wait is Part A's since round 34).

## Design review

**The whole-brief review is closed after round 40** (coordinator, 2026-12-02). Design issues found during
implementation are answered in the PR that meets them, with this brief updated in that same PR. The next review round
only confirms the round-40 answers.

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
| 8 | Astra (`out/review/f8-brief-astra8.md`) | 15 (6 P1, 9 P2) | Revised (r9), **narrowing and reuse**: Astra confirmed the numbering against F6 at `07d4657`, round 7's resolutions and Part B's share of F0. Rounds 6–8 each found 15 issues, most from admitted extremes far beyond the data and from binary64 decisions certified by exact fallbacks, so this revision changes the approach. **Narrowing** (§3.4, §11): every motion-relevant bound is the Player, C2, Golem, Gladius and hangar data times a stated margin — radius 150–800 mm (data 330–390), half-segment 25–300 mm, leg gap 175–1,200 mm (350/590), spread 125–1,000 mm (250), `jumpHeight` 0–1 m (0.5), gaits ≤ 15 m/s (7.2), inertia 25–60/s (50), `maxClimbAngle` 20–70° (50), lift speed 0.5–10 m/s (3.5) and acceleration ≤ 5 m/s² (1.2), any support ≤ 10 m/s, walker velocity ±100 m/s (a 111.8 m fall is 46.8 m/s), vehicle sections ±2¹⁸ mm (the C2 52.6 m), environment sections ±2²⁰ mm (`c2_hangar`'s pad 111.8 m), walkers ±2²² mm of their frame, sensors 50–2,000 mm (500) — refused by name beyond, each a register row with an at-bound and a first-refusal test; values the brief cannot read without the archive are printed by PR 1 and reported before PR 2 if beyond. **Reuse / cast decision** (§4.5, §9.3): the narrow phase adopts F4's reviewed contact contract — binary64 from rebased integers with a proved error bound (`E` < 10⁻⁵ mm at the admitted extents), every decision taken with a larger margin — instead of exact certification: features are inflated by `δ_h` = 10⁻³ mm, a hit is required at `r` and forbidden beyond `r + 2δ_h`, overlapping features absorb inclusion errors, and the oracle checks the contract; the closed-form features stay as its distance function (conservative advancement is built for F4's rotating box and would cost more for a translating capsule). Removed: the `I512` predicates, uncertain bands, certified entries (F8-19), interval-end certification, exact cylinder membership, exact walkability, the zero-inertia case, the rollback probe, and the witnesses that existed only for the old extremes (the 300 m grazing pass, the 2·10⁹ mm diagonal edge, the 267-bit walkability case, the 40–100 m/s decks). **Findings:** **1** PR 2 migrates `phase1_route` (the Golem as `vehicle` and pilot placement, its pilot seat as `start_seat`) and asserts `vehicles[0]`, the pilot placement and the seat's section are the Golem on the prepared record; PR 4 the spawned incarnation (§8, §14). **2** carriages are swept relative to their own motion, so a jumping rider never meets its deck's underside; with the 10 m/s bound the deck also cannot pass the capsule's bottom in a tick (§4.5). **3** no rollback: an obstructed step-up is blocked at `f₁`, the end of a clear sweep; clearance asserted on the committed pose (§4.6). **4** removed by narrowing: a support moves at most 166.7 mm a tick, below half the least leg gap (a cross-section admission rule), so a deck that crossed the feet is always inside the probe's span and the per-triangle crossing test sees it; the 1 m-per-tick deck is refused (§3.4, §4.6). **5** `disp` is checked exactly in Moving from its second tick and bounded otherwise, covering an arrival with a same-tick redeparture; checkpoint and next step compared (§6.3). **6** removed by the tolerance contract: an inclusion error is caught by the inflated neighbouring feature, and the witness's 1.8·10⁹ mm vertices are outside admission; its shape at admitted coordinates is a required hit (§4.5). **7** removed structurally: the touching class reaches `r + 2δ_h`, so every swept triangle starts beyond `r_h` and every root is positive; the moving-away case is touching and unblocked (§4.5). **8** the oracle classifies the start exactly with the same thresholds and inward test, either outcome accepted within the error of a boundary (§4.5). **9** apertures carry a role (door, gear, other) from placement data; non-doors keep their initial row and refuse orders; the shaft check covers doors that are not any lift's gate or landing door — free doors and every lift's gateways — as the runtime's `LiftDrivenRigs` filter does (§3.2, §6.2, §6.3). **10** a close defers only if the collision in force was open, so reversing an unfinished opening closes at once (§6.2). **11** `UC_CREATE`'s orientation: F4's conversion, a pure-yaw check, `facing` by `atan2`, and the stored orientation re-derived from `facing` (§7.1). **12** one capsule axis per query, normalised in binary64, used by every predicate and given to the oracle (§4.5). **13** `box_cast_bounds` takes the AABB's integer bounds (doubled half extents), so odd widths are exact (§6.3). **14** §3.6 gives both payloads' field order, widths, signedness and units; magnitudes are unsigned, `jumpHeight` 0–1 m, a hand-encoded fixture pinned. **15** fixtures and the pinned world-toy digest migrate in PR 1, which runs the existing corpus against F6's frozen witnesses; PR 2 freezes PR 1's run for the encoding-5 projection (§10, §14) |
| 9 | Astra (`out/review/f8-brief-astra9.md`) | 13 (6 P1, 7 P2) | Revised (r10). Astra confirmed the numbering against F6 at `0c2b89e`, Part B's coverage of F0 and round 8's resolutions, and read the real prepared `phase1_route` record and packs. **Measured first** (§3.4's new table: the gitignored prepared packs read with the wire contract): the C2 70,093 triangles and 52.6 m, the Golem 12,362 and 8.7 m, `c2_hangar`'s hangar 364,206 and 224.5 m, `golem_showcase`'s 112,798 and 77 m, Lorville's 257,024 and 344 m, the large hangar 131,628 and 217 m, **Green Glade's exterior 4,726,803 and 9,623 m**; the Golem's pad 1,106 m from that exterior's origin. **1** the narrow walker and capsule limits kept; environment extents raised to ±2²⁵ mm (3.5 ×), triangles to `2²⁴` per environment and `2¹⁸` per vehicle; a separately bounded index per section — leaves of 4–8, at most 20 bytes per triangle, 94.5 MB for the exterior and 104 MB for the bundle (round 8's `2n`-node bound would have been 353 MB) — and no spatial partition (precision is already local to each query; 157,354 exterior triangles span more than a 65.5 m cell, so cells would only add duplication); the complete recorded bundle admitted and opened in PR 1 (§3.4, §4.5, §10). **2–3** `phase1_route` is split: today's definition becomes `phase1_clearance` for F7's clearance runs; `phase1_route` becomes the flight scenario — the Golem as `vehicle` and only, pilot placement, `start_environment` 0 (Green Glade's exterior), Lorville's one pad free for F11's touchdown; the prepared record's `vehicles[0]`, placement, start level, traversal clips and start seat all asserted to be the Golem; `contact_gate.ps1` takes an explicit `-Vehicle`; F7, F10 and F11 amended (§8, §14). **4** a touching triangle blocks an inward displacement beyond the clearance available (to `r − 0.25 mm`, by convexity), and every committed pose is re-checked as the next tick classifies it with the last clear pose as fallback — F4's rule (§4.5). **5** collide and slide tracks the elapsed fraction for the carriage-relative sweep; the probe, adjustment and commit check run against end-of-tick geometry, so the carriage's motion applies once; a carriage-mounted ceiling tested (§4.5–4.6). **6** an automatic crossing first checks the destination stance capsule; refused, the epoch is unchanged and the crossing retried (§5.2). **7** the contract is stated in distances; the reported time comes from a 48-step bracket on computed distances, never from the root formula, and the four clauses are proved from distance bounds and convexity; the probe span (4.1 m), adjustment (4.6 m) and lift box cast (64 m) bounded separately (§4.5, §9.2). **8** an admission slope rule `r_g sin θ tan θ ≤ g ÷ 2` makes the steepest walkable slope standable and keeps every plane the step limit accepts out of the probe's start (§3.4, §4.6). **9** PR 1 migrates all three built-in bundles, F6's `route_encoded()` included, with interiors for all five owners and the bound environments' world grids, every pinned digest updated, F6's cases run through normal admission (§10). **10** §3.6 follows pack v2's bincode (u64 lengths, one-byte bools), spells out every ladder field with fixed-point rungs, and pins a nonempty hand-encoded ladder. **11** a jump needs a positive impulse; `jumpHeight = 0` consumes the sequence and changes nothing else (§4.3). **12** restore refuses any sparse row for a gear or other aperture; `dir` is stored at each departure by stop index, zero-travel arrivals included (§6.2–6.3). **13** F8-10's numerator held in `i128` (`< 2⁷⁷`); the stale 2³¹ mm witness replaced by each section kind's admitted endpoint and first refusal (§9.1, §10). **Sweep against the real packs**: absolute `interior` positions moved to `i32` mm (micrometres overflow at 2.1 km, the exterior reaches 9.6 km); the walker position bound checked against the Golem's 1,106 m pad; every environment is `Deck` only, the vehicles carry the grid triangles the crossings need (C2 946, Golem 12); the Golem has one `Seat` pose (`pos_sit_pilot`); `c2_hangar` and `golem_showcase` have no bundle today, as §3.5's writer change expects |
| 10 | Astra (`out/review/f8-brief-astra10.md`) | 13 (4 P1, 9 P2) | Revised (r11). Astra confirmed the numbering against F6 at `86fb4fd` (ABI sizes, capability bits, encoding 5, checkpoint v7, the unchanged 196,992-event bound), recounted the prepared packs (Green Glade's exterior 4,726,803 triangles and 9,623,206 mm, the route bundle 5,197,910), the Golem-only route freeing Lorville's pad, round 9's crossing, jump, sparse-row and F8-10 fixes, and Part B's coverage of F0. **1** every member is met with the walker's motion relative to it in detection **and** response: a carriage is swept with the relative displacement even when the walker is still, the skin backoff and the slide act on the relative remainder and velocity, so a carriage pushes a free walker; ships are declared quasi-static (their end-of-tick pose for the start classes, sweep and response); when a carriage leaves no clear pose (a walker held against static geometry) the walker stays clear of the static geometry and the carriage triangle joins the overlap set, counted in `walk_overlaps` (the pinch); a free walker under a descending ceiling and one trapped against a floor tested, checkpointed mid-pinch (§4.5, §9.2, §12). **2** the bracket's upper end is a verified point: the nominating feature's closest approach within its valid interval, else the whole segment–triangle minimiser found as `contact.rs`'s cast finds it, else the nomination is dropped (provably not a required hit); review r10's `(0,0,0)`/`(510,0,0)`/`(0,100,0)` case pinned against the oracle with and without the first step (§4.5). **3** an admission **stance clearance rule** `(g + r) cos θ ≥ r + 1 mm` for Stand and Crouch keeps the body capsule a skin clear of every plane it can stand on (the Player 610.6 / 462.8 mm); review r10's 800 mm actor refused, an actor at the rule's equality tested standing and reacquiring on 60° and 53.13° planes (§3.4, §4.6, §10). **4** the real-pack acceptance split by pad: at Green Glade's exterior the prepared start, the walk inside the Golem under its own grid (`DRAK_Golem` (0, 0, −9.81) m/s², not inheriting) and the departure aboard, with stepping out asserted to float (the exterior has no gravity); at Lorville the grounded walk-out, the frame switch and a controllable walker; F0's "ship → hangar frame switch" checked and unchanged (it is the Lorville and `c2_hangar` crossings); §4.8's route-gravity sentence corrected; B5 split likewise (§4.8, §5.3, §10, §16). **5** the `interior` grid carries the extractor's own µm min/max and µm/s² gravity in the world section's types, and both `GridRule`s come from one conversion; odd-millimetre and sub-millimetre boxes tested in worldless and world-bound sessions (§3.2, §3.4, §3.6, §10). **6** restore accepts a latch only with the walker's pose epoch, a membership never ahead of the walker's and, at equal membership, its frame; older memberships kept for the body-relative move; each fence mutated and the next crossing compared with uninterrupted execution (§2.4, §4.2, §10). **7** the touching allowance is clamped at zero, so tangential and outward motion is always admitted and the lower touching band only keeps or increases its distance; tangential travel and gradual escape from `δ = r − 0.4 mm` tested (§4.5). **8** locality and the rebase bound use each query's own swept AABB (the lift's whole 64 m leg included): walker-shaped queries `e_q < 2¹³` mm, the lift's `< 2¹⁹` mm, rebased offsets `< 2²⁷` mm, `E` unchanged with a fiftyfold margin; a pad at the far end of a 64 m leg against brute force (§4.4, §4.5, §9.2). **9** the index bound is for the whole forest, `20 N + 32 T` (an empty partition has no tree, a tree of up to 8 triangles one leaf); PR 1 verifies the counts, PR 2 (which builds the index) measures it; sparse partitions tested (§4.5, §10). **10** every successful departure clears `blocked`, zero travel included; settling stops on `blocked` only in Closing or Gateway; restore refuses `blocked` elsewhere; a held gate clearing above a within-skin contact with zero opening and dwell, checkpointed and compared (§6.3, §10). **11** `-Vehicle` selects a `vehicles[]` entry and, where it has several placements, one by `-Placement` or `-Environment`; the selection is passed to the PIE gate (`-UCContactVehicle=`, `-UCContactPlacement=`), which probes that ship and verifies the selected entry's streamed level and digests; the non-pilot Golem and the C2 in both hangars exercised (§8, §10, §14). **12** both F10 fixtures migrate in PR 1 — the terrain identity test with inputs from one `bundle_inputs` function and a witness tightened to the changed vehicle section, the Unreal builder with a bundle for every record and the actor digest — with the terrain deep-refusal and worldless record tests run (§10, §14). **13** every first-person definition requires `start_seat` from PR 2 (`golem_showcase` → `pos_sit_pilot`, `phase1_clearance` → the C2 pilot seat); the driver runs in every first-person game scenario; B5 gains a startup check for each, `golem_showcase` included (§8, §16). **Sweep of Part A**: relative motion — the touching rule's inward test per member's relative displacement, ships declared quasi-static, the stance check against end-of-tick geometry less the overlap set, F8-10's and §9.2's bounds re-derived with the carriage's push (moves `≤ |d| + 1.34 m`, probe span `< 5.6 m`, adjustment `< 6.1 m`); bounds for one shape applied to all — the rebase bound and `E` re-derived for every query shape, the forest bound for every partition size; lossy re-encodings — only the grid box (every other `interior` value is converted once from its source or copied from integer contact data); hand-built bundles and records — beyond the two named, `scenario_verify_tests.rs` (four sites), the deep refusals' world-rename (`SCPrepareDeepTests.cpp:365`, a `World` dereference under `if (Record.Bundle)`) and vehicle-change index (`:536`), and the record round trip's input count (`UCScenarioTests.cpp:862`) migrate in PR 1; codec- and contact-only bundles audited and left |
| 11 | Astra (`out/review/f8-brief-astra11.md`) | 12 (3 P1, 9 P2) | Revised (r12). Astra confirmed the numbering against F6 at `4486c92`, recounted the packs (4,726,803 exterior triangles, 9,623,206 mm, 5,197,910 in the pre-split route) and found round 10's resolutions holding (the forest bound, lossless grid boxes, the restored facing fences, the destination-stance check, the zero-travel unblock, the separate Green Glade and Lorville outcomes) and Part B's coverage of F0, subject to 12. **1** the terrain level is scoped by scenario, `TerrainLevelPath(scenario, frame, texels)`, so `phase1_route` and `phase1_clearance` each have their own level and stamp, and F10's bundle-digest check is kept; both prepared in both orders and both `-Check`ed (§8, §10, §14). **2** the stance clearance margin is two skins, `(g + r) cos θ ≥ r + 2 mm`: a swept landing stops the body at most `r + 1.003 mm` from the plane, so the feet end at least 0.99 mm below it and the airborne crossing `h₁ ≤ 0` holds; review r11's actor (`μ = 1.0006 mm`) refused, and an actor at the new limit on the integer-mesh 4:3 plane lands on its first contact tick and walks grounded (§3.4, §4.6, §10). **3** an endpoint that activates on a walker after its stage 5 (a stage-6 opening, a clip ending) is not deferred: it is classified and counted in `walk_overlaps` at activation (a stage-6 activation check), met at the next sweep start as a penetration, and the end-of-tick guarantee is stated against the collisions the walker's stage 5 used; the publication and a checkpoint on that tick tested (§4.1, §4.5, §6.2, §10, §12). **4** the slide projects against the computed binary64 unit normal, not its ppm copy, with a 2 s-unit outward bias and per-axis rounding away from the triangle, so the next sweep never judges the remainder inward; review r11's `(1, 2, 0)` wall tested both ways along it (§4.5, F8-10). **5** §4.5 is the carriage's one contract — it pushes a walker and is never stopped by one — and §6.3 and both lift register rows now say so; collide and slide is integer throughout: each carriage's stored step splits into advanced and remaining parts that always sum to it, advanced by the same toward-zero rule as the walker's move (F8-9); a fractional static hit followed by a moving-carriage hit pinned against an independent recomputation (§4.5, §6.3, §9.1, §11–§12). **6** the sweep, probe and adjustment bounds re-derived from the three-dimensional velocity bound (`|d| ≤ 2.887 m`; moves `< 4.23 m`, probe span `< 6.8 m`, adjustment `< 7.3 m`, walker-shaped boxes `< 10.7 m`, still `e_q < 2¹³` mm); the support limit enforced as 600,000,000 s-units per axis per tick, tested at the limit and one unit beyond, and a (100, 100, 100) m/s create tested (§4.4, §4.6, §9.2, §10). **7** the finite-edge case's forbidden-hit companion is a different path (`(1000, 25, 0)` mm, exact minimum about 372.13 mm), since moving the penetrating original out by `3δ_h` still hits (§4.5). **8** gravity follows geometric containment: a walker past the exit condition whose exit was refused takes its parent's gravity while keeping its membership, retried each tick; the consequence (indefinite membership off a ship faster than 100 m/s) recorded; tested over successive ticks for a velocity refusal and a destination-clearance refusal (§5.1, §10, §11–§12). **9** sensors are stored as the enclosing ship-frame AABB of all eight transformed trigger corners (`lo` rounded down, `hi` up), admission applied to it, declared; a rotated trigger tested with a walker in the extra corner (§3.2, §3.4, §3.6, §6.2, §12). **10** start-seat presence is checked at source load against the effective camera (absent means first), the seat resolved at prep and in the deep check, the recorded seat compared shallowly, so a clean prep and record-only startup work; the default-first synthetic definitions migrate and the three-environment, three-placement assertions move to `phase1_clearance` (§8, §10, §14). **11** the PIE gate verifies the probed actor's observed placement binding and its pose against the selected pad before probing; the Lorville run handed the pilot C2 fails before any probe (§8, §10, §14). **12** B3 requires each sample to carry the walker's incarnation or a lifetime counter, with no interpolation across a lifetime break and late samples of an older incarnation discarded; tested with re-creation and a delayed sample; the wire stays PR 3's (§16 B3, §17) |
| 12 | Astra (`out/review/f8-brief-astra12.md`) | 9 (3 P1, 6 P2) | Revised (r13). Astra confirmed the numbering against F6 at `4486c92`, recounted the packs (4,726,803 exterior triangles, 5,197,910 across the route), reproduced the corrected finite-edge miss at 372.134 mm, and found round 11's resolutions holding (scenario-owned terrain, start-seat boundaries, the walker incarnation requirement, the registrar hour workload, PR 4's dependency on F9). **1** a downward-adjustment obstruction becomes the support only if it passes step 2's own test (the step limit under the grounded law, the crossing under the airborne); otherwise the walker is held above the probe's candidate, counted; and the step limit is measured from a reference height `min(f₀'_z, z_s)` that held feet never raise; review r12's 50 mm / 93 mm approach run for 120 ticks with the support and feet asserted (§4.3, §4.6, §10). **2** probe contacts at the start are kept (`t = 0`, the closest point) and decided by the same per-triangle tests; the probe provably finds every crossed plane ending at most `g + r_g` above the feet, and the crossing test refuses any higher one, which is not a support (Declared); review r12's 45° deck moved `(−160, 0, +160)` mm lands the walker 320 mm up, pinned on both targets with a steep-deck refusal (§4.6, F8-11, §9.2, §10). **3** the contact gate compares the actor's root with a resting transform derived from the vehicle's gear supports on the environment surface (`uc_rules::placement::resting`, Declared until F7's rule) and checks the gear points against the posed surface, keeping the observed placement-ID check; the Green Glade and Lorville walking fixtures place the Golem by the same rule (§5.3, §8, §10). **4** the grounded move follows the support plane (`d = vel + ρ ẑ`, F8-20, saturated per axis), so horizontal gait speed holds uphill and down; tested on the 4:3 plane at RunFast (§4.3, §9.1, §10–§12). **5** simultaneous touching constraints are projected together; antiparallel pairs admit zero normal displacement within 3 s-units, rounded away from the nearer wall, so neither wall is approached and the corridor's metre survives in both wall orders (§4.5, §10). **6** stage 5's start classification runs before the zero-motion stop, so a timed opening onto a stationary walker is counted; checkpointed the tick before clip expiry (§4.5, §10). **7** `Section::validate` keeps single-section checks; the owner resolution, ordinals, aperture count and a recomputed carriage AABB over both endpoints (required equal) run at `sim-pack-merge` and session admission; a bundle whose open gate protrudes beyond the stored box refused (§3.2, §3.5–§3.6, §10). **8** probe contacts stably sorted by `(t, key)` and grouped against each group's anchor; the least passing triangle supplies `c_z` and the plane; ordinals and traversal order permuted in the witness (§4.6, §10). **9** B3: channel A gates the 50 mm display error, channel B the stream's correctness (stale, duplicate, lifetime breaks) (§16 B3). **Sweep of Part A** for a state change taken on one path while another path's check is bypassed: support recording (the downward obstruction, 1; revalidation now re-applies walkability and `V_sup`, so a deck rolled past `maxClimbAngle` is dropped as the probe would refuse it), probe candidates (start contacts, 2), endpoint activations (the always-run start classification, 6), relocations (the destination-clearance check now applies to F5's body crossings of walkers as to ship crossings, `Place` alone excepted); checked and unchanged: aperture closes (occupancy on all three paths: stage 1, 4 and 6), openings (counted on every path), stance changes, restore |
| 13 | Astra (`out/review/f8-brief-astra13.md`) | 9 (4 P1, 5 P2) | Revised (r14). Astra confirmed the numbering against F6 at `f67a1ee`, recounted the packs (4,726,803 Green Glade triangles, 9,623,206 mm, 5,197,910 across the pre-split route), and found the scenario split, terrain ownership, gear-based placement witness, destination-clearance check, zero-motion overlap check and Part B's reservations holding. **Findings 1–3 and round 12's 4 are answered by one restatement, "the grounded tick, as one law" (§4.3)**: under the grounded law a walker's height changes only along its support (its transport and the slope's rise `ρ`) or by the ground step. **1** the slide under the grounded law uses the hit normal projected into the support plane, so the walker never rides up an obstacle; a riser the body meets (on level ground exactly those above `g`) blocks the forward motion that would cross it; review r13's approach stops with the feet about 27 mm short of the 591 mm riser at the floor's height; the 120-tick test asserts the horizontal position against both faces of a finite box (§4.3, §4.5, §10). **2** the grounded law stores the tangent velocity (`u_z ← ρ`, F8-20), so release and relocation keep the slope's vertical velocity; the downhill crossing through a grid boundary relands on the next tick, tested both ways at speed with braking after (§4.3, §4.6, §10). **3** the step test measures only height beyond the walker's slope — from the support's own surface under the contact, a coplanar triangle passing — and `d₀ = vel` is the slope-following move; review r13's 60° actor keeps its support at 15 m/s on one triangle and across a coplanar seam; at a ramp's top a landing tread is measured from the ramp's edge; on slopes the body blocks some risers below `g` (Declared) (§4.3, §4.6, §10). **4** every touching and hit constraint is an affine half-space in the walker's frame with its member's remaining displacement; one joint projection over them; when infeasible the carriage constraints are dropped and the commit check reaches the declared pinch; tested from an already-touching start in both member orders, restored on the first pinched tick (§4.5, F8-10, §10). **5** the joint rounding is the first of the eight per-axis roundings that the next sweep accepts, zero normal progress allowed (no outward bias), else zero; the `(1,0,0)`/`(−500000,1,0)` wedge tested with the next sweep's acceptance asserted (§4.5, F8-10). **6** the depth-cutoff test uses a synthetic admitted stance and exact lattice displacements on one walkable deck: landing three s-units inside `g + r_g`, airborne three outside (§10). **7** grouping: byte equality across traversal orders with ordinals fixed; each ordinal assignment a fixture with its winner computed independently, equal across targets and restore (§10). **8** at both merge and admission the declared `owner` must match the resolved section kind, extents and vehicle-only parts follow the resolved owner, and seat rows must name distinct `Seat` poses; paired owner-kind, wrong-kind and duplicate-seat fixtures (§3.5, §10). **9** no per-actor walkability table: decided per query from the triangle's own normal; admission with 1 and 64 actor sections shows no per-triangle growth (§4.6, F8-2, §10). **Where a finding was not quite right**: 8 says the `interior` payload has no vehicle/environment discriminator; §3.6 has had an `owner` byte since round 9, so a decoder can apply the declared kind's extent — but nothing tied the declared kind to the resolved section, which is the gap closed here |
| 14 | Astra (`out/review/f8-brief-astra14.md`) | 8 (5 P1, 3 P2) | Revised (r15). Astra confirmed the numbering against F6 at `f67a1ee`, recounted the packs (4,726,803 Green Glade triangles, 9,623,206 mm, 5,197,910 across the pre-split route), found rounds 9–13's resolutions still specified and Part B sufficient for its deferred review. **1** the `door` role follows the runtime's own classification (`CollectDoors`, `SCExploration.cpp:132`): a bound rig's door record, or the Mannequin `Open`/`Close` pair on one fragment, with gear decided first — so the Golem's root-owned entry door is a door; its clip at speed 1 and its origin the centre of its closed triangles (Declared); PR 1's archive test sweeps every aperture of the C2, Golem, Gladius and scenario hangars against an independent re-implementation of the runtime rule and asserts the Golem's entry door; PR 2 opens it from its initial state and walks through (§3.2, §3.5, §10, §12). **2** every `start_seat` is a full pose id (`child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot` for the Golem in `phase1_route` and `golem_showcase`), matched exactly once; merge and admission require one seat row per `Seat` pose and distinct `Seat` pose ids; tested through `scenario-start` and the deep check (§3.5, §8, §10). **3** a joint projection is taken only within the budget `|x| ≤ |d| + Σ|ρ_c|` (velocity likewise), which static constraints always meet; over it, empty, or with no passing lattice point while a moving constraint is kept, no bounded response exists: the carriage constraints are dropped and stay dropped for the rest of the tick, leading to the pinch; the `x' = 0` fallback applies only with static constraints; the oblique and the exactly opposing pair tested (§4.5, §10). **4** under the grounded law the slide is solved in the support's frame of motion, so a riser on the rider's own carriage is at rest there and blocks as on a still floor; members moving relative to the support keep the full normal; the same floor-and-box geometry at rest and rising, equal support-local outcomes, and a separate pushing carriage (§4.3, §4.5, §10). **5** a relocation of a grounded walker sets a stored `reacquire` flag; the next ground step accepts, once, the grounded step test against the carried feet with the finite contact, besides the crossing test; review r14's ramp-edge crossing regrounds and an airborne approach from below still fails (§2.2, §2.4, §4.6, §5.2, §10). **6** the prepared start uses an initial support query: the authored exit end's height as reference, the interval `e_z ± g`, the anchored ordering, horizontal millimetre rounding re-queried before the height and the final checks; competing floors and a slope tested through prep, the deep check and the first `UC_CREATE` tick (§8, §10). **7** the riser fixtures start at verified clear poses and a measured touching pose (26.83 mm short); zero offset is kept only as the declared penetrated start (§10). **8** F8 needs F6 for Part A: the dependency, F0's F8 row and its waves amended on this branch (Part A in wave 3 after F6; PR 3 alongside F9 with a test catalog at `crates/ucsim/src/registrar_test_catalog.rs`; PR 4 after F9 merges), and the Part A contracts F9 can consume named (Dependencies, §14, `WP-F0-phase1-plan.md`) |
| 15 | Astra (`out/review/f8-brief-astra15.md`) | 9 (4 P1, 5 P2) | Revised (r16). Astra confirmed the numbering against F6 at `d04ee52` (the version approved for implementation), the pack decode (4,726,803 Green Glade triangles, 9,623,206 mm, 5,197,910 across the pre-split route) and the full Golem seat id, F0's waves, and Part B's sufficiency. **Findings 1, 4 and 5 are answered by one restatement, "the response is one bounded problem" (§4.5)**: contact constraints, a fixed per-walker push budget and the per-axis velocity limits; accepted at a lattice point the next sweep accepts; the pinch only when that bounded problem fails. **1** one push budget per walker per tick, 166.7 mm (one carriage's largest step), whatever the number of carriages, spent as responses lengthen the remainder; §9.2's bounds re-derived from it (moves `≤ |d| + 166.7 mm < 3.06 m`, probe span `< 5.7 m`, adjustment `< 6.7 m`, walker boxes `< 10.1 m`); the oblique pair tested with 15 other carriages moving (§4.5, §9.2, F8-10, §10). **2** one height tolerance for stepping and blocking: the touching rule lets the body reach `r − 0.25 mm` of an edge, so the step limit is `g_s = g + 0.25 mm` and the feet can never be over a riser the probe refuses; the 1 mm-per-tick approach added for 589/590/590.25/590.26/591 mm boxes and review r15's 589.889 mm actor (§4.3, §4.6, §5.2, §8, §10). **3** the seat exit end is stored in µm through the pack, so the prepared start's authored and rounded queries see different positions; the seam fixture runs through encode, decode, prep and the deep check (§3.6, §8, §10). **4** the per-axis ±100 m/s limits are faces of the velocity problem, not a clamp; review r15's `(100, 100, 0)` m/s against the `(−2, 1, 0)` wall stores `(50, 100, 0)`, tested through a tick, publication, checkpoint and restore (§4.5, §10). **5** the solve is over the intersection of the contact constraints and the budget (the bounded KKT point, the ball's multiplier by bisection), and the pinch applies only when that fails; a feasible bounded case and the infeasible pairs tested (§4.5, §10). **6** the door predicate mirrors both `CollectDoors` branches: a single-procedural record matched on its transition tag alone, a two-clip record on open and close tags, and the generic Open/Close pair whenever the data predicate fails, record or not; a reversible transition clip gives both durations; transition-only and nonmatching-record fixtures beside the Golem assertion (§3.2, §10). **7** `reacquire` is set for a walker grounded at the start of stage 6, kept through that stage's later automatic relocations, and consumed by the next motor tick whether or not a ground step runs; both sequences checkpointed with the support identity asserted (§2.2, §5.2, §10). **8** the takeoff tick's move gets the airborne three-dimensional response, never the support-plane one; a standing jump into a 45° overhang tested with its stored velocity (§4.3, §4.5, §10). **9** `dest` and `to_offset` hold canonical values in every lift phase (`dest = at`, `to_offset = at_offset` in Idle, Opening and Dwell; `to_offset` replaced only by a successful departure), assigned on every transition and validated on restore; the cold Idle row and the Idle row after a shortened ground leg pinned (§6.3, §10) |
| 16 | Astra (`out/review/f8-brief-astra16.md`) | 8 (2 P1, 6 P2) | Revised (r17). Astra confirmed the numbering against F6 at `d04ee52`, the pack counts (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route), F0's waves, round 15's resolutions (destination clearance, the `reacquire` lifetime, the airborne takeoff response, canonical lift `dest`/`to_offset`, scenario-owned terrain and placement checks) and Part B's sufficiency. **1** a grounded edge hit (on a member at rest relative to the support, something walked into) first tries one step attempt from the backed-off pose — lift by `g_s`, forward by the rest of the move, probe and settle under the grounded step test — committed only if every sweep is clear, the step test passes, the adjustment is unobstructed and the commit check passes, else discarded whole; review r16's walker 100 mm short of a 590 mm box climbs it while an identical 591 mm box keeps blocking, both for 120 ticks (§4.3, §4.5, §10, §12). **2** the bounded problem is solved by enumerating faces — the closest point of each affine set, and with the ball active the sphere centred at the set's minimum-norm point, a zero-radius intersection recognised explicitly — with no multipliers; review r16's tangent case `(120, 160, 0)` and budgets one s-unit either side pinned on both targets (§4.5, §10). **3** the lattice acceptance uses the same member-relative predicate as the solve and the next sweep (remaining step for the displacement, whole step for the velocity); a receding and an advancing wall tested (§4.5, §10). **4** grid containment has its own queries: a local boundary query and a per-object parity ray from the capsule centre to the grid tree's bounds, with its own locality box; indexed against brute force deep inside a box and inside two overlapping grid objects (§4.4, §5.2, §10). **5** the lift queue is stored in canonical order (ascending `stop + 1`, zeros last) on every enqueue and removal and checked at restore; out-of-order calls pinned mid-leg (§6.3, §10). **6** the door role finishes `CollectDoors`: the data predicate evaluated across all bound rigs, then a driven joint (procedural attachment joints, else binding tracks) present on a bound rig; missing-joint and multi-rig fixtures, and the archive sweep's re-implementation carries both stages (§3.2, §3.5, §10). **7** the prepared-start seam fixture uses two coplanar floor triangles sharing the oblique edge `2x + y = 2,999` mm, whose probe queries select different keys (asserted independently) at the authored `(999.6, 999.6)` and rounded `(1000, 1000)` mm positions, before the refusal is asserted (§8, §10). **8** the non-pilot Golem gate run passes `-Environment 0`, and the run without it is asserted refused before PIE; the two C2 checks kept (§8, §10) |
| 17 | Astra (`out/review/f8-brief-astra17.md`) | 8 (2 P1, 6 P2) | Revised (r18). Astra confirmed the numbering against F6 at `d04ee52`, the pack counts (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route), round 16's changes (the F9 dependency, queue ordering, two-stage `CollectDoors`, the oblique seam fixture, the Golem's `-Environment 0`) and Part B's sufficiency. **Findings 2–4 are answered by one restatement, "the step-up: one rule" (§4.3)**, the conventional step-up: when a grounded hit is a possible step (`c_h_z − z_S(c_h) ≤ g_s`), rise as far as is clear up to `g_s`, advance, settle, against geometry fixed at the tick's end, and accept only onto the tread of what blocked. **1** the parity ray is decided exactly: projected-edge signs, the face normal's X sign and the forward-ray sign in `i128` from the lattice centre and integer grid vertices, the top-left rule on exact zeros; review r17's diagonal-face box tested with both windings and the membership asserted independently (§5.2, §10). **2** the step-up commits only if the settled support is the tread of the edge that blocked (within 1 mm of `c_h` at its horizontal position); review r17's 591 mm thin rail with a landing beyond is never crossed, an identical 590 mm rail is (§4.3, §10). **3** the rise stops where it is blocked instead of requiring the full `g_s`, so review r17's slab no longer strands the walker; a ceiling over the tread with no room for the standing capsule rejects at the commit check (§4.3, §10). **4** the step-up runs against end-of-tick geometry (carriages at their end offsets, their motion consumed once on success); a leg starting on a new contact rejects it; a rejection restores the backed-off pose, carriage advances and push budget; both outcomes pinned with an independently moving carriage (§4.3, §4.5, §10, §12). **5** tangency uses the cancellation-safe residual `R − |c_A|` (`hypot`) within 4 ulp; every positive intersection radius is kept; review r17's one-s-unit-moved walls keep `z = 16,970` s-units on both targets (§4.5, §10). **6** the solver's faces are enumerated over a working set (planes merged, the most violated constraint added, inactive ones dropped, at most four held, at most 32 additions), a bounded `32 (m + 30)` work per response; non-convergence takes the failure branch; a 1,024-plane fixture checks the response and the work count (§4.5, §10). **7** support transport is one support-local point carried back with the end pose minus the same point carried back with the start pose, exactly zero for an unmoved support; a still rider on a ship parked at yaw 60° and at an oblique attitude drifts zero (§4.3, §4.6, §10). **8** a current-stop lift call in Opening or Dwell is merged before the capacity check (`APPLIED` with a full queue): Opening keeps its clips' timers, Dwell restarts; pinned across restore in both phases (§6.3, §7.3, §10) |
| 18 | Astra (`out/review/f8-brief-astra18.md`) | 8 (2 P1, 6 P2) | Revised (r19). Astra confirmed the numbering and pack counts (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route) against F6 at `d04ee52`, the exact parity signs and the current-stop lift-call order. F6 PR 1 has merged as `32220b7` (#102) and PR 2 is being implemented on `wp/F6-leg`; F8's numbering after F6 is unchanged (Dependencies). **1** the grid's boundary query uses the axis box expanded by `r + 2E`, and the containment (within `E`) and exit (`dist > r`) thresholds are applied separately to those candidates, so a face inside the exit band is never missed; stage 2's gravity uses the same queries; the `r/2` fixture and a walker 180 mm outside a face run through the index with gravity, membership and epoch asserted (§5.2, §10). **2** the solver's working-set loop is driven by the next sweep's own predicate, on `p` and then on its rounding, within the 32-addition cap; review r18's `(−3,600,000, −12, 3.6 · 10⁹)` fixture returns `(0, 0, 3.6 · 10⁹)` on both targets (§4.5, §10). **3** the overhead-slab fixture's edge is back at `x = −345` mm (365 mm of final clearance) with `−245` mm kept as the refusal case, and the settle sweeps up or down to `z*` (§4.3, §10). **4** the step-up's legs are ordinary sweeps with the touching rule (tangent and outward proceed, inward beyond the allowance ends the leg; only a new penetration rejects); the stair beside a tangent wall tested under sustained input (§4.3, §10). **5** the settle is tried at the advance's end and, if that is not the blocking edge's tread, again over `c_h`, the first tread crossed; the 2 mm, 590 mm rail at 12 m/s is stood on that tick with its support asserted, the 591 mm companion blocked (§4.3, §10). **6** the 4-ulp tangency band is resolved exactly by an error-free expansion of `R² − |c_A|²` from the binary64 inputs; review r18's two-ulp case keeps its 18.53 s-unit radius beside exact tangency (§4.5, §10). **7** transport names its inverse pose: the start pose's for the starting feet, the end pose's for the committed feet, each followed by the end-pose carry minus the start-pose carry of that one point; `support_vel` and the release velocity on a rotating tick asserted live and across restore (§4.3, §4.6, §10). **8** §14 follows §10: PR 1 checks its migration against F6's frozen witnesses, PR 2 its encoding projection against merged F8 PR 1 under both flight models (§14) |
| 19 | Astra (`out/review/f8-brief-astra19.md`) | 7 (2 P1, 5 P2) | Revised (r20). Astra confirmed the numbering and pack counts, the route split, the grid exit-band query, exact parity, the transport inverse poses, the frozen-reference sequence and Part B's sufficiency. **1** candidates inside the working set are ranked only if they pass the strict check — within `E` of every constraint of `W` and with a lattice rounding that passes step 2's member-frame predicate — so once `y ≥ 0` joins `W` the selected candidate changes to `(0, 0, 3.6 · 10⁹)`; the fixture asserts the change, the metre along Z and no fallback (§4.5, §10). **2** lattice acceptance is checked in each member's own frame, through F4's integer carry, less the carriage's remaining part, against the member-local normal, as the next sweep computes it; a fallback steps outward along the failing normals by 1 to 64 s-units, keeping tangential travel; review r19's yaw-60° ship with the `(1, 2, 0)` wall keeps the full metre along Z (§4.5, §10). **3** the second settle is at the first parameter where the advance's horizontal path enters the blocking tread's finite footprint (the walkable triangle within 1 mm of `c_h`); the oblique `(150, 150)` mm approach settles on the rail with its support asserted (§4.3, §10). **4** queries return the contact point in member-local coordinates; the step-up carries `c_h` to the member's end pose for the step-height and tread checks, so a legal step on a descending carriage succeeds as on a parked one (§4.3, §4.5, §10). **5** the near-tangency witnesses' expected lattice points are derived independently from the exact residual and step 2's rule: `p_z = 18.529` → `z = 19`, `p_z = 16,970.563` → `z = 16,971` (§4.5, §10). **6** the `x = −245` mm slab case is refused by the settle's obstructed upward sweep, with the obstruction and the rollback asserted; the commit check keeps its forged-end fixture (§4.3, §10). **7** the leg gap's codec range (from 175 mm) and its effective bundle range (from 333,334 µm, the cross-section rule's floor with `V_sup ÷ 60` fixed) are distinguished in §3.4 and the register, the refusal naming the rule; tested at the codec (175 mm) and in a bundle (333,333 µm refused, 333,334 µm accepted) (§3.4, §10, §11). **Sweep of Part A** for checks made in one frame or pose while the next stage uses another: besides 2 and 4, the probe's contact and plane are now stated to be carried with the member's end pose, the pose the step test, `z*`, the adjustment and the commit check share; checked and consistent: the touching classification (member frame, as the next sweep's), walkability (the carried +Z), the crossing test (`h₀` at the start pose, `h₁` at the end, by design), the in-plane normal (walker frame, end pose), the grid tests (one capsule in the ship's frame), the reacquisition step test (the relocated feet against end-pose contacts) |
| 20 | Astra (`out/review/f8-brief-astra20.md`) | 6 (2 P1, 4 P2) | Revised (r21). Astra confirmed the numbering and pack counts, the full Golem seat id, the corrected near-tangency roundings, the slab refusal's stage, the 333,334 µm bundle floor and Part B's sufficiency. **Findings 1, 3 and 5 are answered by one restatement of the solver, "one feasibility predicate, used by every stage" (§4.5)**: `F`, the member-frame lattice check — every original constraint through F4's integer carry, the integer push budget with one s-unit of slack per tick, the per-axis velocity limits — decides ranking, convergence and the fallback; continuous face solutions over a working set only propose. **1** the proposal's eight roundings are ranked by distance to the demand and the first `F` accepts is the response, so ranking and stopping are one test; review r20's fractional `(0.5, −0.5, Z)` rounds to `(0, 0, Z)`, the metre travels, no fallback; round 19's integral fixture kept beside it (§4.5, §10). **2** the step-up first carries the backed-off pose through the support's remaining displacement once, as a sweep against members moving relative to the support, then advances by the support-relative remainder; parked, rising and descending carriages end at the same carriage-local pose (§4.3, §10). **3** no plane merging: `F` checks every original constraint and a violated one joins the working set; review r20's near-parallel walls tested in both orders and directions (§4.5, §10). **4** the blocking tread is the connected coplanar walkable tread at the edge, and the second settle is at the path's first entry into the union of its footprints, keys breaking only ties; the split and unsplit rails give one outcome, the 591 mm rail stays refused (§4.3, §10). **5** the budget is an integer `P_rem` and a slack `σ = 1` granted once per tick; proposals use the real ball, `F` checks the integer debit `L↑(x') − L↓(d) ≤ P_rem + σ`, taken from `P_rem` then `σ`; the tangency fixture extended through a second hit with the cumulative `P + 1` bound asserted, displacement and velocity (§4.5, §10). **6** prep's facing is the heading of the composed exit rotation's forward axis (F8-12), and a vertical forward axis is refused by name at prep and in the deep check; a pitched exit and a vertical one tested through prep, the deep check and the first publication (§8, §9.1, §10) |
| 21 | Astra (`out/review/f8-brief-astra21.md`) | 9 (1 P1, 8 P2) | Revised (r22). Astra confirmed F8's numbering after F6 (kinds 7–8, commands 22–25, the capability bits, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, the 196,992-event bound), the pack counts (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route), the Golem's single full pilot-seat id and Part B's sufficiency. **1** the contact predicate is defined once, `adm_j(y) ⇔ −dot(y, n_j) ≤ a_j`, and used by the touching rule, the response's constraints and `F`, which applies it to `carry_j(x′) − ρ_j ê_j` in the member frame as the next sweep does (round 20 wrote `F`'s dot product without its sign); inward, outward and tangent motion against a `+X` wall, static and on a ship at yaw 60°, pinned against `F`, the touching rule and the next sweep (§4.5, F8-10, §10). **2** when every constraint `F` refuses is already in the working set, the set's other candidates are tried in their order, each with its ranked roundings, before the fallback; review r18's integral fixture returns `(0, 0, Z)` from step 3 without the fallback (round 20's returned `(0, 4, Z)` at `k = 16`), review r20's fractional fixture is unchanged, and review r19's rotated wall now resolves in step 3 at `(4, 2, Z)`, with a separate pinned fixture for the fallback (§4.5, §10). **3** the debit compares exact squared norms first: a response that does not lengthen the remainder costs nothing; `(−1, 1, Z)` → `(0, 1, Z)` after the slack is spent tested for displacement and velocity (§4.5, §10). **4** the slack controls the boundary: a face the real ball misses still proposes its minimum-norm point, and `F`'s integer budget decides; the one-s-unit-short tangency is accepted at `(120, 160, 0)` mm with debit `P + 1`, two s-units short or one short after the slack is spent pinch (§4.5, §10, §11, §12). **5** the six limit faces are working-set members like the contacts, entering only when `F` refuses on them (a set with both faces of one axis skipped), `W` at most four (the proposal's face set plus the joiner), the fallback along one direction (the normalised sum of the failing feasible-side normals, else the most violated); the bound re-derived per solve, `512 c_F + 4,160` checks (`c_F = m + 1` displacement, `m + 4` velocity), the work counter exercised with contacts and limit faces in `W` together (§4.5, §10). **6** the blocking tread is gathered in its own tread box (`c_h` and the second settle's probe over the advance's horizontal path), connected within it; the entry is exact in `i128` on integer-carried footprints and rounded to the nearest s-unit (F8-21); review r21's `(201, 96)` mm approach commits at `(0, 171,940,299)` s-units on the rail top, and the indexed tread equals a full scan (§4.3, §4.4, §9.1, §10, §11, §12). **7** declared, not detected: the probe samples once a tick, so a tread wholly between two successive probes (narrower than the tick's travel less the probe's diameter; never for the Player's data) is passed at the support's height; the 589, 590 and 591 mm rails pinned together at 200 mm a tick, and the 589 mm rail stepped onto at 120 mm a tick (§4.3, §4.6, §10, §11, §12). **8** the probe sphere has its own reduced feature set — two offset faces, three edge cylinders, three vertex spheres — and the error argument carries the 62.5 mm least radius; the oracle runs face, edge and vertex tangencies and the start classes at that radius (§4.5, §10, §11). **9** PR 2 amends `docs/04-persistent-universe.md` §3, the canonical encoding specification (encoding 5, checkpoint v7, the walker grammar, the sparse ship rows, restore's checks), and the golden bytes and §2.4's fixtures are written from and checked against it (§2.4, §10, §14). Owner questions unchanged |
| 22 | Astra (`out/review/f8-brief-astra22.md`) | 7 (1 P1, 6 P2) | Revised (r23). Astra confirmed the numbering after F6 (kinds 7–8, commands 22–25, the capability bits, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, the 196,992-event bound), the round-21 resolutions and Part B's sufficiency. **1** the support-plane condition is a constraint of the grounded solve, not a projected normal: an equality face `(x − ρ_S ê_S) · n̂_S = (d − ρ_S ê_S) · n̂_S` when every contact is on a member at rest relative to the support, one-sided (never lowered through the plane) when some contact moves relative to it; every contact keeps its full normal, with no `|n_t| < 10⁻³` threshold; `F` gains clause (iv), the plane condition on the lattice point (never lowered; raised by at most 2 s-units of rounding; exact on a level support); a carriage pressing a grounded walker down is a pinch against its support; review r22's 1:2,000 ceiling under sustained input keeps the feet on the floor and the head's clearance, with parallel, sloped and carriage variants (§4.3, §4.5, §10, §11, §12). **2** F8-21 orders crossings by an overflow-free quotient-and-remainder comparison (Euclid's steps, operands never above the originals), also deciding exact ties; a 60°, 201 m long-edge fixture whose cross-multiplication needs more than 127 bits, checked against the exact oracle on both targets (§4.3, §9.1, §10). **3** the integer debit stays the responses'; each F8-9 split is uncharged and adds less than `2√3` s-units of non-collinearity to the path, so the tick's moves total at most `|d₀| + P + 1 + 4 · 2√3` s-units; a non-collinear split after the tangency fixture exhausts the slack tested (§4.5, §9.1, §10, §11). **4** the exception is restated by the support each endpoint probe selects and the tick's actual travel: a low tread competes with the floor only within `√(r_g² − (r_g − h)²)` of its edge (15.78 mm for a 1 mm lip), and the Player's own landing at 100 m/s travels 377.78 mm on its first grounded tick; the register row rewritten; a Player landing-to-rail regression (589 / 590 / 591 mm) and the lip's selection region added (§4.3, §4.6, §10, §11, §12). **5** refused by name at prep as a Phase 1 contract, since no prepared scenario has such a binding (the C2's eight sensors sit in their containers and its one lift carries only its gate and inner buttons; the Golem has no sensor or lift): a carriage-owned sensor opening a free aperture (by the writer, which alone sees the owner) and a carried door that is not its lift's gate (by the writer, merge and admission); the shaft check's origins are therefore fixed; synthetic refusals and the vacated and displaced positions tested (§3.2, §3.5, §6.3, §10, §11, §12). **6** a door's ticks must agree across every qualifying rig its clip binds, else the writer refuses the aperture listing each rig with its ticks in rig-id order; tested at speeds 1 and 2 in both enumeration orders, 1 and 1 accepted, a non-qualifying rig ignored; the archive test lists real multi-rig apertures (§3.2, §10, §11, §12). **7** PR 2 runs `DeepRefusals` on `phase1_clearance`, asserting that the wrong-environment and wrong-vehicle-level cases executed with their refusals, and reports them as not applicable on `phase1_route` (§10, §14). Owner questions unchanged |
| 23 | Astra (`out/review/f8-brief-astra23.md`) | 5 (2 P1, 3 P2) | Revised (r24). Astra confirmed the numbering after F6, round 22's other resolutions (the measured limits, the forest bound, the route split, the epoch fences, destination clearance, the overflow-free tread ordering, the per-split allowance, the landing-to-rail regression, the explicit F10 negative runs) and Part B's sufficiency. **Findings 1 and 2 are answered by one restatement of the support-plane condition, per member's own contribution (§4.3)**: with `h` the height change across the support plane relative to the support, the response keeps `h(y_d) ≤ h(y) ≤ h(y_d) + λ`, `λ` the largest rise of a moving contact relative to the support — nothing lowers the walker through the plane, a member at rest relative to the support never lifts it, a moving one at most by its own rise; one equality face when `λ = 0`. **1** in a pinch the support faces of a carriage support are released with that carriage's other constraints, for the displacement and the velocity; `x′ = 0` is then always available; the walker stays under what held it, the deck moves past its feet (no triangle penetrated, nothing joins the overlap set), and the ground step leaves it blocked at `f₁`, grounded on the deck, `support_vel` the carriage's step, counted once in `walk_blocked`; review r8's rider fixture extended to assert the per-solve release, the support, counters and velocity, and the next restored tick (§4.3, §4.5, §10, §11, §12). **2** a sideways push contributes no rise (`λ = 0`), so a refused 591 mm riser keeps blocking in mixed contact sets; review r23's fixture pinned in both contact orders, the 1 mm lateral push surviving and the feet on the approach side, with a rising variant bounded by its 20 mm rise (§4.3, §10). **3** the support faces' insertion (the equality in `W` and every `A` from the first round; with `λ > 0` lower and upper faces joining when `F` refuses on clause (iv)), their tie key (after the contacts, lower before upper, before the limit faces), their feasible-side normals (`±n̂_S`) in the fallback, and clause (iv) in `c_F` (`m + 2`, `m + 5` under the grounded law); a 45° overhanging carriage wall moving `(50, 0, 20)` mm adds the lower face and keeps the 100 mm along Y, its work counter checked on both targets (§4.5, §10). **4** on a vehicle with a lift, a door whose qualifying rigs have different origins is refused by name at prep (one stored origin cannot reproduce the runtime's per-rig shaft test); equal origins give that one, and a liftless vehicle stores the least rig id's; tested on opposite sides of a path box's boundary in both enumeration orders (§3.2, §6.3, §10, §11, §12). **5** a ship that joins a walker's contact set at stage 6 (F6's arrival, an F5 crossing) is counted on arrival by a new arrival check after the activation check, the walker not moved, then met as a start penetration; the end-of-tick guarantee lists it; an outside-grid hull overlap beside the arrival-entry test checks membership, the counter on both ticks and restore (§4.1, §4.5, §5.2, §12). Owner questions unchanged |
| 24 | Astra (`out/review/f8-brief-astra24.md`) | 5 (1 P1, 4 P2) | Revised (r25). Astra confirmed the numbering after F6, the recounted pack sizes (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route), the measured limits, the route split, the earlier resolutions (destination clearance, epoch fences, the multi-rig origin refusal, the explicit F10 negative runs) and Part B's sufficiency. **1** the lift is per member: `λ_j` counts a moving member's rise only when its own contact can push the walker up (`n̂_j · n̂_S > 0`), so review r24's vertical wall rising 20 mm lifts nothing; and no member's motion relaxes another's constraint — every contact on a member at rest relative to the support is also checked on `y_∥`, the response with any lift removed (an in-plane companion half-space in the solve, joining when `F` refuses on it, keyed after its contact; `c_F` at most `2m + 2` / `2m + 5` when `λ > 0`), so a refused static riser blocks in every mixed-contact solve; the rising-wall fixture and a lifting chamfer beside the riser, each in both contact orders, assert the committed horizontal position and the rise (§4.3, §4.5, §10, §11, §12). **2** the arrival check runs for every walker against the members its last clearance check tested — its last successful destination-clearance check in that stage 6, else its stage-5 commit check — so a ship crossing into a parent after a lower-id walker's own crossing is counted; tested in both persistent-id orders with the counter and restore (§4.5, §5.2, §12). **3** a sustained pinch passes through released support (`walk_blocked`), carriage overlap (dropped while touching, first counted in `walk_overlaps` when the deck is newly penetrated at `γ > g + 0.5` mm, then by every start classification) and support loss (no candidate once `γ > g + 1 mm + 2 r_g`, 841 mm for the Player; airborne, falling through the penetrated deck, Declared); the sustained-ascent fixture runs through all three with a restore on the tick before penetration (§4.5, §10, §12). **4** a grounded tangent velocity over the limits is fitted along the slope — the support-relative horizontal speed scaled by the exact rational `φ`, `ρ` recomputed, at most one v-unit of F8-20 rounding saturated — when recording a landing and when forming a grounded move; a jump fits its tangent part before adding `v_j`; the Player's uphill landing on `z = 1.1 x` at 100 m/s stores about `(90.91, 0, 100)` m/s along the plane, tested with a same-tick relocation and the next restored tick (§4.3, §9.1, §9.2, §10, §11, §12). **5** `walk_*` counters are host diagnostics like `dropped_sends`: walker-ticks (at most one per walker per tick), zero at session creation and after every successful `uc_restore`, saturating, never in the checkpoint or the state hash; every comparison across a restore compares per-tick increments (§7.4, §10, §12). Owner questions unchanged |
| 25 | Astra (`out/review/f8-brief-astra25.md`) | 6 (2 P1, 4 P2) | Revised (r26), **restructured**. Astra confirmed the numbering after F6, the recounted pack sizes (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route), the route split, destination clearance, the epoch fences, the revised arrival check, the restore-counter baseline and Part B's sufficiency. **Findings 1 and 2 were the same failure as rounds 22–24's** — a walker crossing a refused static riser on lift from somewhere else (an earlier slide iteration; a second moving carriage) — because moving members' lifts and static constraints shared one joint solve, and each round's patch opened another path. **Collide and slide is now two phases (§4.3, §4.5)**: **Phase A**, the walker's own move, collides and slides against every member frozen at its pose at the tick's start in the support's frame of motion, under the grounded law with the support-plane equality and the step-up as the only way up — rounds 13 and 17's law with no moving member in it, which never pinches; **Phase B**, each member moving relative to the support pushes in canonical order by the least displacement along its own contact normals that resolves its own relative step (never lowering the walker, lifting it at most by its own rise through its own up-facing contacts), each push clamped alone against everything else, the up-facing at-rest contacts' in-plane half-spaces included, and the pinch when no clamp keeps it — a carriage gives way, or for non-carriage geometry against a carriage support the support is released (round 23's release). Lift comes only from a member's own push; `λ`, the per-member companion and clause (iv)'s mixed variants are gone; the bounded problem and the single predicate `F` remain, now posed by three callers (Phase A's responses, pushes, clamps); the push budget is shared by the tick's pushes; the path bound counts `N_s ≤ 4 + 4K` splits; the work bound is `8 + 12 K` solves a tick; carriages are never split (Phase B advances each by its whole step). Declared consequences: a walker following a receding member is one tick behind; two carriages closing from opposite sides — the earlier in canonical order pushes, the later gives way; a carriage that lifts and holds the walker lifts it for real. **Restated fixtures**, values derived independently: round 15's bounded case (now a carriage wall `−x + 0.4 y ≥ 50` mm, the push clamped to `(0, 125, 0)` mm; at 100 mm the carriage gives way), the receding wall, the integer split, the step-up's time rule (an end check), the released support (Phase B's release), the budget and oblique pairs (Phase B pinches); the tangency fixtures pinned as solver fixtures with unchanged values. **1** the two-hit riser from 28 mm short with a 3 mm carriage lift, **2** the 591 mm box on a carriage translating along its edge beside a chamfer carriage rising 20 mm — each in both contact orders, the feet on the approach side (§10). **3** retired: the clamp's in-plane half-space is a linear constraint on the response itself, evaluated like every contact on the carried integer response with the member-local in-plane normal, so no lift-removed vector is formed or rounded (§4.5 `F` (v), F8-10). **4** the overhanging wall faces down, so its push's support faces are one equality face (asserted), the response `(30, 100, 0)` mm; a separate fixture adds an up-facing face (`h_c` = 20 mm) whose push minimum lies below the floor, so the lower face joins `W` and the push is `(30, 20, 0)` mm (§10). **5** the C2-speed sustained pinch asserts the direct clear-to-penetrated transition (544.33 to 602.67 mm, no touching tick) and its first `walk_overlaps` increment; a second fixture ends a tick inside the touching band (the uncounted touch); both restore on the tick before penetration (§4.5, §10). **6** the tangent fit takes the first of the exact scaled point's four horizontal neighbours, ranked by distance, whose recomputed rise fits all three limits (else a 5 v-unit-margin truncation); the mixed-sign landing on `z = 2x + 1.5y` stores `(−42,106, 4,000,056,141)` with rise 6,000,000,000, tested on both targets with a relocation and a restore (§4.3, §9.1, §10). Owner questions unchanged |
| 26 | Astra (`out/review/f8-brief-astra26.md`) | 9 (5 P1, 4 P2) | Revised (r27). Astra confirmed the numbering after F6, the recounted pack sizes (4,726,803 Green Glade triangles, 5,197,910 across the pre-split route), the route split, the membership bands, destination clearance, the epoch fences, round 25's tangent-fit and sustained-pinch fixtures, and Part B's sufficiency. **Decision (coordinator): pushes by moving members are removed from Phase 1.** Findings 2–8 all came from round 25's Phase B, and every structure for pushes (rounds 22–25) produced new P1s; Phase 1 needs no member to push a walker it is not carrying — riders are transported by their support, a lift departs only with its path clear and its doors closed, a closing door waits for its doorway, ships are parked or walked in their own frame, and supports faster than 10 m/s carry no walker. **The motion is now (§4.3, §4.5): the support's transport, swept; then the walker's own move (Phase A), with no Phase B.** The transport is swept against everything not moving with the support and stops at the skin on newly met geometry, the rider lagging its support (round 23's release becomes this lag). In Phase A every carriage other than the support's is an obstacle over its **whole swept volume for the tick** (its triangles' prisms along its axis, tested as triangles; the capsule wider than any carriage step), so the walker never enters space a carriage occupies at any time in the tick; a carriage that reaches a walker anyway (after a restore, a `Place`, or a walk into its path after departure) is overlapped and counted in `walk_overlaps`, not displaced, and the walker leaves by the start-penetration rule — asserted unreachable on the C2 automation route and in the clearance scenario. **Removed**: Phase B, the push budget and its once-per-tick slack, the budget ball with its ball-active and ball-missed candidates and exact tangency residual, the push and clamp solves, the support faces' lower and upper variants and the clamp's in-plane half-spaces, the support release, closing-carriage priority, push velocity updates and the receding-member lag bound; the bounded problem now has only frozen constraints, so it never pinches (`x′ = 0` is always accepted). **Re-derived**: a solve costs at most `424 c_F + 1,920` checks and a tick at most 8 solves (round 25: `512 c_F + 4,160` and `8 + 12 K`); the walker's own moves total at most `|d₀| + 280` s-units, the transport at most `|v_sup|`. **Fixtures**: deleted those that existed only for pushes (the budget and oblique pairs, round 15's bounded case, the tangency, slack and debit fixtures, the overhanging wall and its lower face); restated as obstacles and overlaps the free walker under a descending ceiling, the walker beside a static wall, the receding and advancing walls, the riser fixtures with moving carriages (in both contact orders, the feet on the approach side) and the integer split; the stopped transport and the sustained pinch now by transport lag and Phase A's start classification. **1** the transport is swept: translating- and yawing-ramp fixtures start clear (asserted) and commit clear of a hangar wall 40 mm away, the rider lagging by the remaining 60 mm (§4.3, §4.5, §10). **2–8 retired by the cut**: **2** no push, so no pushing member's second face to penetrate; **3** no clamp, so no partial advance to re-apply a constraint to; **4** no push, so no lift to carry the walker past a riser's in-plane constraint; **5** no release retry — a stopped transport keeps the rider at its last clear pose; **6** no push velocity — the stored velocity is Phase A's response (or the ground step's tangent); **7** no pushes, so no winner between closing carriages — both are obstacles and overlap a walker they reach; **8** no lag bound is claimed — a walker trails a receding carriage's swept volume (Declared). **9** every step-up leg (rise, advance, each settle's adjustment) sweeps against Phase A's geometry — static geometry at end poses, the support's carriage at its end offset, every other carriage's swept volume — and the final check is the settled pose's commit check; no separate end check; the intermediate-only obstruction (a 20 mm bar crossing the advance during the tick, clear of the settled pose) is pinned: the advance meets its swept volume and the step-up is rejected (§4.3, §10, §11). §18 records **walker pushes** as a named Phase 2 follow-up with that consequence. Owner questions unchanged |
| 27 | Astra (`out/review/f8-brief-astra27.md`) | 7 (2 P1, 5 P2) | Revised (r28). Astra confirmed that **the no-push scope can meet F0's exit check** — lift transport, door deferral, ladders and seats, and the ship → hangar crossing each have a path to acceptance — and the numbering against F6 at `d04ee52`, the route/clearance split and Part B's observer and registrar gates. **1** each stage's start is classified against the geometry it sweeps: the transport's at the starting feet against the transport's geometry (without the rider's own carriage), Phase A's at the feet the transport actually reached, the rider's carriage at its end offset; a cabin descending 100 mm a tick with a ceiling on the same carriage 40 mm above the head, with zero input and with moves toward the carried ceiling and wall, gives zero overlaps (§4.5, §10). **2** the velocity is solved for the same quantity as the displacement — the support-relative velocity — and recomposed with the transport actually achieved; the per-axis limits apply to the recomposed velocity as shifted faces; after a blocked carry the walker inherits the achieved transport, after a takeoff the achieved transport plus its response with `v_j`; the rider walking into its own carriage's front wall publishes exactly the carriage's 60 mm a tick, parked and moving versions compared through publication, release and restore (§4.3, §4.5, §10). **3** the ordinary vertical adjustment sweeps against the swept volumes too (every move of the walker avoids them; the probe and the commit check stay at end poses); the moving-bar fixture beside a 500 mm tread blocks at `f₁` and completes the next tick (§4.5, §4.6, §10). **4** the transported starting feet `f₀′` are the feet the transport actually reached, so the probe's reference after a blocked transport is the held feet; on the specified fixture `γ_end(n) = 58⅓ n − 39` mm gives step 15 the last supported (836 mm) and step 16 the first without a candidate (894⅓ mm), checkpointed on step 15 (§4.3, §4.5, §10). **5** the `|d₀| + 280` s-unit path bound covers ordinary slide segments only; a step-up's legs are bounded each by itself (rise `≤ g_s`, advance `≤ |d₀|`, settle within the adjustment bound), and a successful settle is the tick's ground step; both bounds asserted on the 590 mm box (§4.3, §4.5, §9.2, §10). **6** prism faces carry a transient face ordinal after the authored key (0 start cap, 1 end cap — the physical triangle — and 2–7 the side triangles on the diagonal from `v_k` to `v_{k+1} + w ê`; face 1 alone at zero travel); ties and the overlap set use the full face key, and the end-pose commit check exempts a physical triangle only through its face 1; start-cap, side-only, reversed-traversal and zero-travel cases against an independent swept-volume query (§4.5, §10). **7** each `Grid` object's mesh, as the parity test quantises it, must be closed — every undirected edge used by an even number of its triangles — checked at merge and admission and refused naming the object and an unpaired edge; a missing −X face and a T-junction refused, the real C2 and Golem grids accepted (§3.5, §5.2, §10). **D22**: §18 names AVBD (Augmented Vertex Block Descent, SIGGRAPH 2025; the owner's decision D22, `docs/04-persistent-universe.md` §8, PR #104) as the planned basis of the "walker pushes" follow-up, the walker a kinematic body in the AVBD solve. Owner questions unchanged |
| 28 | Astra (`out/review/f8-brief-astra28.md`) | 5 (2 P1, 3 P2) | Revised (r29). Astra confirmed that the no-push scope still meets F0's exit check, the numbering against F6 at `d04ee52` (the 196,992-event bound unchanged), the recounted pack sizes (4,726,803 Green Glade exterior triangles, 5,197,910 across the pre-split route), that **the prepared C2 and Golem grid meshes pass the even-edge closure rule after dropping degenerate triangles** (the rule's statement already drops them; §10 records the check), and Part B's gates and PR 4's dependency on F9. **1** the support-relative velocity `u` is Phase A's own variable through every iteration, and every Phase A exit — no hit, `d = 0`, four iterations, a committed or rejected step-up, a takeoff — finalises `vel′ = u + v_T` with the achieved transport (saturated per axis when no solve ran), so a jump beside a wall that stopped a 60 mm carry after about 39 mm publishes the achieved transport, tested through publication, restore and the first airborne tick (§4.5, §10). **2** a downward adjustment's obstruction becomes the support only if it is a physical triangle at its end pose (static geometry, the support's carriage, another carriage's end cap) and passes the step test; a transient prism face can stop the adjustment and hold the walker above the probe's candidate but is never recorded; the receding-plate fixture asserts the floor's support key, the published velocity and the next restored tick (§4.6, §10). **3** the transport excludes only **the support's rigid part** — a carriage support's carriage, or a non-carriage support's member less its carriages — so a carriage of the supporting ship stays an obstacle; the counter-travelling lift stops the transport a skin short with zero overlaps, the co-moving control carries the full 100 mm (§4.3, §4.5, §10). **4** the descending-cabin fixture keeps its 60-tick zero for standing and side-wall walking; the jump asserts zero on takeoff and the declared non-rider overlap (one increment) on the next tick, the cabin's swept volume meeting the now-airborne walker, across restore (§10). **5** the held height is an interval from the cast contract, `ĥ ∈ [39 mm − 2δ_h − 1 s-unit, 39 mm)` (about 38.998–38.999 mm), and the transition ticks — first penetration at step 11, last supported 15, first without a candidate 16 — are computed independently from it, holding for every `ĥ` in it; the actual value stays bit-equal across targets and restores (§4.5, §10). Owner questions unchanged |
| 29 | Astra (`out/review/f8-brief-astra29.md`) and Kimi K3.1 Pro (`out/review/f8-brief-kimi29b.md`), two independent reviews | 13 (Astra 5: 1 P1, 4 P2; Kimi 8: 2 P1, 6 P2), no overlap | Revised (r30). Astra confirmed the no-push scope, the numbering against F6 at `d04ee52`, the pinch interval (first penetration at step 11, support loss at 16) and Part B; Kimi, a new reviewer, confirmed the numbering and F6's event bound, the automation and ship → hangar acceptance paths, and Part B's scope and dependencies. **Astra 1** a ship's `Hull` is swept over every part of a query's path on which the axis may be outside that ship's grid — from `t_x`, the swept axis's first meeting with a grid face, for a path starting inside — so a walker leaving at 100 m/s stops at a closed hull wall 500 mm beyond the face, membership and epoch unchanged, beside an open-exit control that relocates (§4.4, §10). **2** a carriage of the supporting member with an unchanged offset is part of the support's rigid part for the transport, so a parked wall behind the walker no longer registers an overlap; parked walls ahead and behind tested beside the counter-travelling lift (§4.5, §10). **3** the earliest hit sets where a downward adjustment stops, and the support is chosen among the eligible physical triangles touching at the stop, by canonical key; the plate translating along its edge records its end cap, the receding plate still holds the walker (§4.6, §10). **4** a stance change takes effect at once after the tick's ground step and the support is re-probed with the new stance before `grounded` is published, so a jump never departs from a ledge the new probe misses; checkpoint after crouching at the edge, then a fresh jump (§4.7, §10). **5** the descending-cabin jump asserts the −102.725 mm airborne displacement as well as the one overlap (§10). **Kimi 1** the leg plan's units are now stated — `L` in s-units, `E` in µm, `v` in µm/s — and with them the equations as written reproduce 298, 418 and 268 (checked by an independent script); the review read `L` in µm, and its proposed factors of 60 would be wrong for s-units; `⌈√(2EL) ÷ v⌉` is evaluated exactly as the least `n` with `(n v)² ≥ 2EL`, no `libm`, in F8-13 (§6.3, §9.1, §10). **2** every newly recorded support — landing, promoted obstruction, step-up settle, reacquisition, stance re-probe — must have its transport within `V_sup`, else the walker is airborne with no support; 600,000,000 accepted and 600,000,001 refused on acquisition, across restore (§4.6, §10). **3** `F`'s clause (iii) holds `|h(x′) − h(d)| ≤ 2` s-units for every non-zero response, `x′ = 0` only the loop's explicit blocked response, the fallback's direction projected into the support plane; a sloped-support fallback fixture (§4.5, §10). **4** the inertia step is written as rounding half away from zero (F8-5; `⌊…⌉` had meant that, not a floor); positive and negative fractional gaps at 25/s and 60/s tested (§4.3, §10). **5** the allowance is converted once to the response's units, `⌊a × 3,600,000⌋` s-units, read as v-units for the velocity; a non-zero allowance through the yaw-60° member accepted at 180,000 and refused at 180,001 by `F` and the next sweep alike (§4.5, §10). **6** a door's effective speed mirrors the runtime: unknown, zero or negative `DoorAnimationSpeed` is 1; unknown, zero and negative fixtures, and two rigs that agree only after the fallback (§3.2, §9.2, §10). **7** `EasingDistance` 0 is refused by name before any division (Phase 1 limit; the runtime's instant ramp is not admitted), the least value the acceleration bound admits accepted (§3.4, §10). **8** the gait speed in v-units is the stored µm/s times 60, exact (a v-unit is 1/60 µm/s); the proposed `round_half_away(speed ÷ 60)` would divide by 3,600, so the conversion is stated and a 7,200,001 µm/s gait pinned at 432,000,060 v-units instead (§4.2, §10). Owner questions unchanged |
| 30 | Astra (`out/review/f8-brief-astra30.md`) | 6 (1 P1, 5 P2) | Revised (r31). Kimi was unavailable this round. Astra confirmed the no-push scope, the numbering against F6 (the 196,992-event bound unchanged), Part B, the recounted pack sizes, and that both round-29 findings the brief declined were correctly declined (the lift plans' 298, 418 and 268 ticks with `L` in s-units; 432,000,060 v-units for a 7,200,001 µm/s gait). **1** a ship's `Hull` is part of a query over its **whole path**, with the ordinary start classes at the start pose, whenever the path may leave the union of the ship's grid objects — no mid-path activation, so a closed wall 100 mm beyond the face, which round 29 classified as already penetrated at activation and let the walker cross, now stops it on the near side; the 100 mm and 500 mm walls and the open exit tested, asserting the side of the wall and the membership epoch (§4.4, §10). **2** the leaving decision is a separate **grid-transition test** on the capsule centre's path, exact in `i128` with the parity ray's signs: grid crossings are candidate transitions only, and union containment between them decides; an internal face between overlapping objects never brings the `Hull` in; an internal-face path with a hull triangle beyond it and a control that leaves the union tested, against a big-integer computation (§4.4, §10). **3** a downward adjustment's support is chosen at the reported hit pose, among the eligible physical triangles within `r + 2δ_h` there; the backed-off feet are committed and give the support's transport; the along-edge and receding plates both kept (§4.6, §10). **4** the support's rigid part is every part of its member sharing its step this tick, in both directions — fixed geometry and parked carriages for a fixed or parked support, carriages stepping alike for a moving one; a walker on the parked lift with fixed ship walls ahead and behind tested beside the round-29 owner and the counter-travelling lift's blocking control (§4.5, §10). **5** the stance re-probe runs whenever the walker is grounded after the ground step, a tick that began airborne and landed included; the edge fixture extended with an airborne approach, a crouch on landing, a checkpoint and a fresh jump after restore (§4.7, §10). **6** a door's duration mirrors the runtime's playback: `⌈60 × LastFrame ÷ (fps × |rig speed × fragment speed|)⌉` ticks, the rig speed with its fallback to 1, the same reversed for a single-procedural close, a zero composed rate refused; a 0–30-frame, 30 fps clip at fragment speed 0.5 takes 120 ticks, not the key-count reading's 62; non-unit and negative fragment speeds and a reversed clip tested (§3.2, §10). Owner questions unchanged |
| 31 | Astra (`out/review/f8-brief-astra31.md`) | 6 (1 P1, 5 P2) | Revised (r32). F6 is fully merged (PR 1 #102, PR 2 #103), so F8's numbering prerequisite is met, and D22 (AVBD) is merged as #104. Astra confirmed the no-push scope, the numbering against F6 §§8 and 13 (the 196,992-event bound unchanged), Part B, the recounted pack sizes, the two round-29 arithmetic findings correctly declined, and round 30's reported-hit support selection, co-moving transport exclusion and post-landing stance re-probe. **Findings 1 and 2 are answered by one geometric rule (§4.4)**: a ship's `Hull` is an obstacle for every query of the walker's capsule whose capsule **may reach outside the union of the ship's grid objects** — the axis not inside it at the start (§5.2's exact containment), or a cast of the capsule inflated to `r + 2δ_h` along the query's displacement meeting a grid triangle — over the whole path. By the cast contract a sweep without the `Hull` kept its axis more than `r + 2δ_h` from the grid boundary, so no exterior hull triangle is ever first met touching or penetrated, even on an approach split across ticks. **1** the 93 mm-a-tick approach to a wall 100 mm beyond the face, the 100 m/s approach and the 500 mm wall stop on the wall's near side, asserted at every tick with the membership epoch; the open-exit control leaves through an aperture and relocates (§4.4, §10). **2** the centre-path test is gone; the interior sideways move near the top face is pinned — axis contained, the ship's gravity, membership unchanged, the `Hull` active by reach and an enclosed hull triangle stopping the walker (the declared trade-off); PR 2's real-pack tests assert that the C2's ramp and side door, the Golem's entry door and the automation's apertures, opened, pass a capsule out with the `Hull` active (§4.4, §10). **3** retired by the restatement: with no centre-path test there are no rational crossing points, midpoints or 133-bit comparisons (§4.4). **4** a candidate support passes only if its transport of the feet it would commit is within `V_sup`, checked during selection, so the group and later groups fall through to the next passing triangle; two sibling decks, one at 11 m/s and one parked, in both ship-id orders, the parked one recorded, restored on the landing tick (§4.6, §10). **5** one door rule: §3.2's, with the composed rate the binary32 product the runtime stores, then the exact ceiling; F8-1 and §3.3 refer to it; rig `1 + 2⁻²³` and fragment `1 − 2⁻²³` give 60 ticks (not the exact product's 61), beside the reversed clip (§3.2, §3.3, §9.1, §10). **6** the inertia fixtures use 25/s and 60/s as endpoints only, 30/s for signed half ties and 36/s for signed 0.4 and 0.6, with integer gaps for acceleration, braking and reversal (§10). Owner questions unchanged |
| 32 | Astra (`out/review/f8-brief-astra32.md`) | 6 (1 P1, 5 P2) | Revised (r33). Astra confirmed the numbering against merged F6 (the 196,992-event bound unchanged), the pack counts (4,726,803 Green Glade triangles, 9,623.206 m extent, 5,197,910 across the route), the lift plans (298, 418, 268 ticks) and the gait conversion, and that the no-push scope and Part B hold. **1** `UC_LIFT_CALL` gains `action u32` at offset 16 within the same command (25): 0 a call, 1 **the lift-owned stationary close** (the runtime's `CloseDoors`, which the C2 automation issues at the lower deck before its ground call), 2 and above reserved; at the current stop with the lift stationary (Idle, Opening or Dwell) it closes the gate and landing doors under §6.2's occupancy deferral and leaves the lift in its canonical Idle row, the carriage's displacement 0; tested on the C2 with a walker in the gate, across a checkpoint, then the ground call departing normally (§6.3, §7.3, §10, §14). **2** a door's baked endpoints follow the same signed playback as its duration: open where the open playback ends (`LastFrame` for a positive composed rate, frame 0 for a negative one), closed where it starts, a reversed close likewise; the writer's last-keys bake changes in PR 1; the negative-rate fixture sweeps the doorway at both endpoints (§3.2, §10). **3** prep resolves every playable option on one rig (positive weight, bound, after owner preference and alias filtering) and requires them to agree on endpoint and duration, else refuses naming the options; unequal options tested in both catalog orders (§3.2, §10). **4** declared: the `Hull` activates near any constituent grid face, a buried one included; the 4 m box inside the 20 m box pins the collision with an enclosed plate, membership and the ship's gravity; the exterior-wall and open-aperture controls kept (§4.4, §10). **5** `scenario-start` and the deep check execute the first motor tick and require it to end grounded on the selected triangle; the exit end 100 mm beyond a ledge refused beside an accepted start over the tread (§8, §10). **6** PR 2 depends on PR #105's floating-point-mode guard, being redesigned: ucsim reads MXCSR at every ABI entry and refuses a non-canonical mode (anything but `0x1F80`'s mode bits), the game's C++ call scope sets and restores the mode, Rust-spawned workers check it at start; the writer's binary32 product is nearest-even; a walker cast and tick under a round-toward-zero caller are refused without the scope and equal the default with it (§9.3, §10); the opening line now places Part A in wave 3, as F0 does. Owner questions unchanged |
| 33 | Astra (`out/review/f8-brief-astra33.md`) | 7 (7 P2) | Revised (r34). Astra confirmed the numbering against merged F6 (the 196,992-event bound unchanged), the pack counts (4,726,803 Green Glade triangles, 5,197,910 across the route), that the C2 and Golem grid meshes pass the closure rule, the lift plans (298, 418, 268 ticks), the gait conversion (60 v-units per µm/s), the no-push scope and Part B. **1** the stationary close removes a queued call for the current stop and keeps every other: with the queue empty the lift stays Idle and nothing departs; with a stop queued, the same tick's stage 4 enters Closing, and the departure check waits for each door's own closing clip, deferral included (the runtime's Closing likewise waits for its doors); both queue states tested with a walker in the gate and a restore during the close, plus the zero-duration departure on the close's tick (§6.3, §7.3). **2** walkability uses `ẑ_m`, the walker's up carried at full binary64 precision from the links' canonical quaternions, never the ppm capsule axis, with one comparison at selection, revalidation, the stance re-probe and restore; F8-2 restated; the quaternion `[453782946, 0, 0, 973140557]` (about 50.000005°) refused at all three on both targets, the ppm axis asserted to give the opposite answer (§4.3, §4.5, §4.6, §2.4, §9.1, §10). **3** §5.2's predicates take their segment as an argument: both parts of the `Hull` test pass the query's own axis (its parity ray from the centre rounded to the nearest s-unit, covered within a unit of a face by part (b)), and membership alone passes the ship-upright capsule; the rolled wall (feet at ship `z = 0`, grid box 800–1,400 mm) added to the cast and destination-clearance tests (§4.4, §5.2, §10). **4** a door call's clips are resolved as `PlayFragmentAt` plays them: each complete outcome (a maximal set of non-conflicting scoped options) gives a combined endpoint and the completion tick of its last relevant clip, an outcome whose options share a channel of the aperture's bones is refused, and agreement is required across complete outcomes only; tested with a disjoint-scope pair (30 and 60 ticks, accepted at 60), a competing pair (refused) and a third empty-scope option (§3.2, §10). **5** carried: `interior` gains a door-links part from the package's `item_port_links` (source, verb, target, verb), run depth-first in link order after an order with a verb, each target under its own rules (a close deferred by occupancy), each aperture set at most once per order; acyclic, at most 8 deep, between free doors, no sensor-bound source; the presenter no longer follows the runtime's links for mapped vehicles; the C2's front hatch tested by reading its links and sweeping the four openings, with a deferred ramp close (§3.2, §3.4–§3.6, §6.2, §10, §11, §12, B5). **6** B5: the mapped driver presents the published endpoint with the local gangway ground stop disabled, as N6's comparison held it off, registered at PR 4; each of the 20 live ramp crossings checks the presented ramp against the packed open surface within N6's tolerances, with the stop never firing. **7** the reversed-clip fixture pinned at four signed rates, ±1 in 60 ticks and ±0.5 in 120, each as open and as reversed close, with both endpoints asserted per rate and direction (§10). **Follow-up found while answering 1** (the coordinator asked for it before the next review): a call for a leg's destination made during the leg stayed queued after arrival, so F8 served that stop a second time after Dwell, where the runtime's `FSCLift::Arrive` cancels it (`SCLift.cpp:389`). Step 5 now removes a queued call for the arrival stop, and restore refuses an Opening or Dwell row with `at` queued. Tested on the C2 with a mid-leg call for the top stop and a restore mid-leg with the call queued: one service, Dwell not restarted, then Idle (§6.3, §10). Owner questions unchanged |
| 34 | Astra (`out/review/f8-brief-astra34.md`, whole brief) and Kimi K3.1 Pro (`out/review/f8-kimi34.md`, §3.2 and §6 against the runtime code) | Astra 5 (1 P1, 4 P2); Kimi 11 (5 P1, 4 P2, 2 P3) | Revised (r35). Astra confirmed the numbering against merged F6 (kinds 7–8, commands 22–25, ABI v3.4, encoding 5, checkpoint v7, the 196,992-event bound), the pack counts (4,726,803 and 5,197,910 triangles), the grid closure, the lift plans (298, 418, 268 ticks), the gait conversion, the no-push scope, round 33's resolutions and Part B. **Astra.** **a1** `F` gains clause (iv), non-lengthening, `x′ · x′ ≤ (⌈|x|⌉ + 66)²` in `i128`, because the support-plane equality does not contain 0; a refusal by (iv) alone goes to step 3 and has no fallback direction; the `z = x/2` wedge under the `1001x − 2000z ≥ 0` ceiling pinned in both solves (`x′ = 0`, `u′ = 0`) (§4.5, F8-10, §10). **a2** every linked target is authorised on its own: a locked target refuses a linked open, keeps its row and stops its branch; `UC_DOOR_ORDER` reserves `access u32` at 16 (0 in PR 2), whose bit 0 (Ship Link's owner override) and the door group PR 4 defines in B5; tested with an unlocked source, a locked target with its own link, an unlocked sibling and a replay (§6.2, §7.3, B5, §10). **a3** in Idle and Open a queued `at` is consumed before any target is chosen; both command orders tested; resolved once with Kimi 2 and 6 (§6.3). **a4** door outcomes are factored into scope components, the endpoint and both ticks compared per component without enumerating outcomes, a component of more than 16 options refused by name; the 32-pair fixture and a per-component archive report (§3.2, §3.5, §10). **a5** F8's timers add no exhaustion condition and F6's whole-call preflight is retained; the low-watermark test paired with a restored walker and a moving lift lacking one tick's watermark headroom (and the serial reserve): restore and publication succeed, the step returns `UC_INVALID` before either advances (§6.4, §10). **Kimi** — its reading of `SCLift.cpp`, `SCVehicleLifts.cpp`, `SCVehicle.cpp`, `SCExploration.cpp` and `sim_pack.rs` checked line by line and found right in every finding; no arithmetic in this round's findings needed correcting. §6.3 now follows `FSCLift` step for step, retiring rounds 4–33's Gateway phase, sorted queue, current-stop merge and fixed door timers. **k1** aperture rows gain `credit` (published in `UcAperture`'s former reserved word): a reversed stroke resumes where the door is, exactly for a reversible clip and proportionally (Declared) for a two-clip door; Closing, Waiting and Opening end when their doors settle, so a closed Idle lift departs without a Closing and an open one settles Opening at once; half-stroke and already-at-end tests (§6.2, §6.3, §7.4, §10). **k2** the close is accepted only in Opening or Open, leaves the queue unchanged and the target is chosen only after the doors have settled closed; the empty, `[at]`, `[at, top]` and nearer-call-during-Closing cases tested; round 33's removal of a queued `at` at the close is retired (§6.3, §7.3). **k3** lifts carry call sources (the press's gateway door verbs, from the interaction links); `UC_LIFT_CALL` gains `source u32` at 20; a source opens its gateways at the press, a blocked leg gets one retry by the queued request's opening verbs and is then cancelled, so a closed shaft door no longer starves the queue; the gateway `legs` mask is dropped; the C2's Exit Ship press, retry success and retry failure tested (§3.2, §3.6, §6.3, §7.3, B5, §10). **k4** doors carry `playable` bits: a lift-bound door that cannot play both ends, and a sensor on such a door, are refused; a free door's unplayable end is unreachable (order `DENIED`, link skipped) (§3.2, §3.4, §6.2, §10). **k5** restore checks every stored stop index and queued source before any use, with forged cases per phase (§6.3, §10). **k6** no merge and no dwell restart: a call for `at` takes ordinary capacity, is consumed in Idle, Open and at the end of Opening, and Opening may hold it; overlaps a3 (§6.3, §10). **k7** the destination stays queued until its arrival and counts toward capacity; the queue keeps insertion order, sources and enqueue ticks (r16-5's sorted order retired); `QueueWaitTime` is the batching wait from the oldest request; ties go to the first queued; distances and `dir` by position from the carriage's actual offset; each tested (§6.3, §7.4, §10). **k8** each door end has a playback tick (all clips the call starts) beside the collision's completion tick; settling and the lift read the playback tick; the long non-posing clip tested (§3.2, §6.2, §10). **k9** `initial_locked` from the door record initialises a free door's `locked`; tested with a sensor and an unlock (§3.2, §6.2, §10). **k10** the writer's root-door discovery reads `frag_tags` and `tags`; a tags-only fixture (§3.2, §10). **k11** declined as a state and the claim narrowed: the power-down changes no door, carriage or request, so `IdlingPeriod` stays carried and unused and F8 does not claim the power events (§6.3, §12, §18). Owner questions unchanged |
| 35 | Astra (`out/review/f8-brief-astra35.md`, whole brief) and Kimi K3.1 Pro (`out/review/f8-kimi35.md`, doors and lifts, round 2) | Astra 9 (1 P1, 8 P2); Kimi 5 (1 P1, 3 P2, 1 P3) | Revised (r36). Astra confirmed the numbering against merged F6 (kinds 7–8, commands 22–25, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, the 196,992-event bound), the pack counts (4,726,803 and 5,197,910 triangles), the lift plans (298, 418, 268 ticks), the gait conversion, the no-push scope and Part B. Kimi's runtime readings checked against `SCLift.cpp` and `SCVehicleLifts.cpp`: all right; none declined. Overlaps resolved once: Astra 3 with Kimi 5 (shaft precedence), Astra 7 with Kimi 3 (multi-rig lock), Astra 1 with Kimi 4 (credits). **Astra.** **a1** aperture rows gain `ccredit`, the collision clock on the completion ticks, beside `credit` on the playback ticks; collision opens on `ccredit`, settling on `credit`; the 60/90 reversal opens collision and settles at `R + 10`, pinned across a checkpoint at `R` (§6.2, §10). **a2** round 34's expected zero was wrong: the fallback's first step `(2, 0, 1)` is the bounded response, now pinned in both solves, the distant candidate's refusal by (iv) asserted separately (§10). **a3** with **k5**: the shaft doors give one aggregate, Blocked over Wait whatever their order, as `SweepLiftLeg` (`SCVehicleLifts.cpp:484–487`); the walker hold applies only when the doors are Clear; both orders, with and without a walker, queue and `retried` asserted after restore (§6.3, §10). **a4** the ground contact needs a leg of at least 10 mm descending in the parent frame and counts a hit only with `n̂ · d̂ ≤ −0.1` (`SCVehicleLifts.cpp:591`, `:606–607`); the parent frame for the runtime's world is Declared (§12); grazing-wall, rolled-ship and 9 mm tests (§6.3, F8-17, §10). **a5** a link's at-end and toggle decisions read the target's `effective` end; a sensor-held target tested through its window's end with a restore between (§6.2, §10). **a6** call sources carry their interaction and are ordered by (entity, interaction); B5 looks a press up by both; two presses of one panel tested through lookup, enqueue, checkpoint and retry (§3.2, §3.4, §3.6, B5, §10). **a7** with **k3**: one authored lock over every qualifying rig, else refused naming the aperture and both rigs, in both enumeration orders (§3.2, §10). **a8** playback ticks are bounded at 600 at write and decode; 600/601 fixtures; register row amended (§3.4, §3.6, §6.4, §10, §11). **a9** link refusals split by evidence: ambiguous rigs, unresolved ports and toggle sources at the writer only; ordinals, roles, lift ownership, sensor sources, graph shape and ranges at writer, merge and admission (§10). **Kimi.** **k1** the lift runs **one arm per tick**, as `FSCLift::Tick` (`SCLift.cpp:393–546`), keeping only the runtime's nested operations (an arrival opening, a cancelled leg's Idle); round 34's settling loop and its 42-step bound are retired; a zero-travel leg is Moving with `n = 0` and arrives on the next tick; restore accepts exactly the between-tick states this leaves (Idle with a queue, and Open with `at` queued, only at `start = K`); tests now match the oracle tick for tick (§6.3, §10, §11). **k2** a Moving `dir` must be +1 or −1 by the leg's direction; zero and wrong-sign rows refused (§6.3, §10). **k3** see a7. **k4** see a1: both credits bounded in every unsettled row, a deferred close included; forged and legal deferred cases tested (§6.2, §10). **k5** see a3. Owner questions unchanged |
| 36 | Astra (`out/review/f8-brief-astra36.md`, whole brief) and Kimi K3.1 Pro (`out/review/f8-kimi36.md`, §3.2 and §6 against the runtime, round 3) | Astra 7 (4 P1, 3 P2); Kimi 7 (1 P1, 6 P2) | Revised (r37). Astra confirmed F6's numbering (kinds 7–8, commands 22–25, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, the event bound), the pack counts (4,726,803 and 5,197,910 triangles), the lift plans (298, 418, 268 ticks), the gait conversion, the no-push scope and Part B's reservations. Kimi's readings checked against `SCExploration.cpp`, `SCShipLinkDoors.cpp`, `SCShipLinkSubsystem.cpp`, `SCLift.cpp`, `SCVehicleLifts.cpp` and `SCVehicle.cpp`: all right; none declined (k6 in part, below). Overlap resolved once: Astra 4 with Kimi 4. **Astra.** **a1** F8 moves to `UC_CAP_WALK` = 131,072 and `UC_CAP_WALK_GRANTS` = 262,144: bit 16 is the merged #105's `UC_CAP_FP_MODE`; a negotiation test against #105's mask (PR 2's mask is #105's plus bit 17; a PR 2 client finds no walking in a #105-only library; the constants pairwise disjoint) (dependencies, §7, §10, §11, §15.2). **a2** restore accepts a Waiting entered from Idle at `K` with its doors as Idle left them (the authored open gate), since Waiting's first arm closes them at `K + 1`; the §10 fixture checkpoints at `K` and compares the close, the deferral and the departure, and refuses the same row at `start = K − 1` (§6.3, §10). **a3** a row settles only when both its playback and its collision strokes are done; one predicate for the stage-6 flags, the lift's stage-4 reads and restore's clip-age invariant (now "one stroke still owing"); the 90/60 against 60/60 reversal pinned (collision and settling at `R + 30`, checkpoint at `R + 20`), with the mirrored gate's departure at `R + 31`; the proportional two-clip reading's §12 row says a lift may wait past the runtime's playback-only settling (§6.2, §6.3, §10, §12). **a4** with **k4**: a Moving `to_offset` must lie on the closed segment from `at_offset` to `o(dest)` — `o(dest)` itself, or, on a leg of at least 10 mm, more than 1.1 mm short of it, as the endpoint rule and the skin leave every contact — checked before the plan is recomputed; opposite-side, beyond-destination and within-1.1 mm endpoints refused, a valid shortened leg and a zero-travel contact accepted (§6.3, §10). **a5** played ladder and seat body clips take the runtime's duration — the exporter's largest key time ÷ fps, else `frame_count ÷ fps` — and end at `⌈60 D ÷ s⌉`; round 35's key count is retired (the sparse 0–30 clip is 60 ticks, not 4); a seat stores six action durations on their own clocks, Retract and Deploy by the rigs' playback rule (Deploy advances when the rigs finish), so the `interior` seat row and its admission change in PR 1 (§3.2, §3.3, §3.4, §3.6, §3.5, §10 PR 1). **a6** the lift box cast has its own contract: a flush start (`D(0) = 0`) is a start overlap; detection at `D_min = 0`, none beyond `δ_h`; at the reported fraction the box within `δ_h` of the triangle and never deeper; the latest slab entry as the normal; then the runtime's 0.1 mm endpoint rule on the integer contact travel **before** the 1 mm skin, so a hit at the authored stop keeps it; the skin and the start and normal classifications are a new Declared row; flush-start, head-on, edge-on, at-stop, 0.05, 0.5 and 1.2 mm tests (§6.3, F8-17, §10, §11, §12). **a7** §9.3 and §10 restated within #105's merged contract (`uc_get_api` exempt, detection best effort, the caller establishing the mode): refusal tested through #105's test-only substitute for the MXCSR read; the real and the restored walker ticks through `UCSim::Call` from a hostile caller mode, bit-equal and the caller's mode restored; no raw call in another mode (§9.3, §10). **Kimi.** **k1** sensors are writers of `target`, never a level: the row's `demand` and `effective` are retired for `by_sensor` (the runtime's `bOpenedBySensor`) with the runtime's `LastInside` and growing `ExitDelay`; at stage 6 occupancy first — a closed, unlocked door is opened and marked — then expiry, which closes a still-open marked door; explicit closes take effect at once, redundant opens are no-ops, a door an order opened is never closed by a sensor, locking gates only the sensor's open; `UcAperture` byte 29 reserved, byte 33 `by_sensor`; direct and linked closes with the box occupied and vacated, a redundant open, a close-and-lock, a lock, restore refusals (§6.2, §7.4, §10, §11). **k2** reversal is the record's transition tag alone; every other door plays its close forward from its own clip, and a shared clip's forward close — which ends open in the runtime — is inert in F8 (a new Declared row: the same pose at every tick, the runtime's recorded end differs); the writer's root-owned bake changes; the archive test prints each door's close mode (§3.2, §3.5, §10, §12). **k3** the lift keeps `retry_stop` (stop + 1), set at every Blocked check, kept through a cancellation and every later phase, cleared only by a departure; `UcLiftState` byte 40 renamed; a cancelled-then-requested-again test with a checkpoint in Idle; restore accepts it in every phase but Moving, never naming `at` (§6.3, §7.4, §10, §11). **k4** see a4. **k5** the data decides: the C2, the only Phase 1 vehicle with a lift, has no rig shared by two door apertures (measured on the prepared pack), and the Golem's seven root-owned apertures share a rig but it has no lift; so the writer refuses two `door` apertures with a common qualifying rig on a vehicle with a lift (a Phase 1 contract, §12's origins row), which makes §6.3's per-aperture shaft scan the runtime's per-rig one; the archive test lists shared rigs (§3.2, §3.5, §6.3, §11, §12). **k6** in part: round 35's `K + 60` is right for a deferral in Waiting (the initially open gate, whose settling tick's arm is Waiting's and departs), and wrong for one in Closing, whose settling tick's arm enters Waiting and departs at `K + 61`; both pinned, with restores at `K` and `K + 60` (§10). **k7** runtime-oracle equality only for cases without a declared difference; walker holds and capacity refusals asserted against a declared oracle, with the unmodified oracle as a control that must differ where §12 says (§10). New Declared items: the inert shared-clip close (k2); the lift box cast's acceptance and the 1 mm skin (a6; the skin, until now only in F8-17, now in §12); amended: the two-clip reversal's settling on both strokes (a3) and the shared-rig refusal in the Phase 1 contracts row (k5). Owner questions unchanged |
| 37 | Astra (`out/review/f8-brief-astra37.md`, whole brief) and Kimi K3.1 Pro (`out/review/f8-kimi37.md`, §3.2 and §6 against the runtime, round 4) | Astra 7 (1 P1, 6 P2); Kimi 3 (3 P3; verdict implement) | Revised (r38). Astra confirmed the numbering against merged F6 and #105 (kinds 7–8, commands 22–25, ABI v3.4, encoding 5, checkpoint v7, capability bits 17 and 18), the pack counts (4,726,803 and 5,197,910 triangles), the grid closure, the lift plans (298, 418, 268 ticks), the gait conversion, the no-push scope and Part B. Each Astra finding was checked against the cited code before the change: `contact.rs:175` rejects on `entry > exit` with `exit` from 1; `ActionClock` is a `float` in both runtimes (`SCSeatRuntime.h:87`, `SCLadderRuntime.h:51`), and a binary32 accumulation of `float(1/60)` reproduces 0.999999702 at frame 60 and frames 61 and 121; `ExecuteDoorOrder` returns before `PlayDoor` when `IsDoorOpen` matches (`SCShipLinkDoors.cpp:414`). None declined. **Astra.** **a1** the box cast's slab test classifies each triangle twice in binary64 (slabs widened and narrowed by their error bounds) and decides the disagreements by the exact rational separating-axis test on the same operands over the closed `[0, 1]`, so clause (ii) holds by construction; review r37's `t = 1` corner–vertex fixture detected by both the cast and the oracle and asserted **before** the authored-stop rule, the binary64-only test shown to miss it, plus seeded near-boundary casts (§6.3, §10, §11). **a2** kept the exact integer rule and Declared the difference: the runtime's binary32 `ActionClock` ends a one-second clip on frames 61 and 121 at fixed 60 Hz frames where F8 ends it on ticks 60 and 120; both pinned in the playback comparison (§3.3, §10 PR 1, §12). **a3** an order for the end its aperture already targets is `APPLIED` with only its lock change and runs no link, as the runtime's early return, and the at-end test precedes the playable test; repeated hatch opens with the ramp closed since, a twice-ordered toggle source, an open-and-unlock on an open door and an order for an authored unplayable end tested (§6.2, §10, §11). **a4** a deferred close now holds the interrupted opening's progress (`credit = done`, `ccredit = open_ticks`) and forms the close's credits only when it clears, so its cancellation resumes the opening exactly and settles by the two-stroke predicate; the 65-of-90 gateway departs when its playback ends, live and from the restored deferred row; restore's deferred bounds follow (§6.2, §10, §11). **a5** the clearance the skin leaves is `b · |n̂ · d̂| − δ_h`, `b = min(c, 1 mm)` of travel, not `1 mm − δ_h`; asserted as 0.15 mm on the `−0.15` wall and 2 µm on the zero-travel pad; the §12 skin row says so (§6.3, §10, §12). **a6** `disp` must be zero on the departure tick and in every stationary state; only an Opening entered at `K` keeps the bounded allowance (0 or `dir`'s sign), since its arrival overwrote the plan; forged departure and Idle rows refused, the real arrival accepted (§6.3, §10, §11). **a7** restore checks each credit against its duration first, then `K − since` against `duration − credit` on each clock, never the overflowing sum; §6.4 states that every clip comparison means this form; the forged row at `u64::MAX − 2` refused without overflow and a long-deferred row there accepted; F6's preflight unchanged (§6.2, §6.4, §10, §11). **Kimi.** **k1** the register now says a queued current stop is consumed by the Idle or the Open arm, an Opening possibly becoming Open with it still queued (§11). **k2** sensor expiry described as the first tick strictly after the delay, `sensor_last + sensor_delay + 1`, in §6.2 and the §10 prose (§6.2, §10, §11). **k3** the sensor-opened link target no longer asserts its own links (a sensor-bound aperture may source none); non-following stays covered by the non-sensor at-end fixture (§10). New Declared item: played body-clip ticks by the exact rule against the runtime's binary32 frame clock (a2); amended: the box cast's skin row with the incidence-dependent clearance (a5). Owner questions unchanged |
| 38 | Astra (`out/review/f8-brief-astra38.md`, whole brief) | 7 (7 P2) | Revised (r39), with the narrowest fix for each. Astra confirmed the numbering against merged F6 and #105 (kinds 7–8, commands 22–25, ABI v3.4, encoding 5, checkpoint v7, `RULES_VERSION` 5, capability bits 17–18, the 196,992-event bound), the pack counts (4,726,803 and 5,197,910 triangles), the lift plans (298, 418, 268 ticks), the gait conversion, the no-push scope and Part B. Each finding was checked against the cited code first: `FSCClipSampling::TrackFrame` samples a reversed clip's tracks from the clip's end (`SCClipSampling.cpp:41`); `StartClip` replaces a playback by clip and target whatever its scope (`SCVehicle.cpp:144`); `ApplyDoorRestPoses` poses each rig from its own record's `IsOpened`, and a door without a record keeps its bind pose (`SCExploration.cpp:212`). The writer-side refusals were measured on the decomposed C2 and Golem packages in the local import cache with a throwaway scan outside the repo: every door clip's tracks end together (the only unequal clip is the C2's gear clip `landing_gear_extend`, by one frame), no clip is listed by two options of one fragment and tag set, and no door record is authored open; the same scan shows the Golem's root-owned panels, fuel port and storage door, and its weapon racks, carry `Open` and `Close` on one clip, so round 36's inert shared-clip close applies to them (the runtime cannot visually close them either). None declined. **a1** a single-procedural door any of whose transition clip's tracks ends before the clip's last key time is refused by name (a Phase 1 contract; the runtime's reversed sampling then resumes elsewhere than F8's credit); 60/90-frame fixture (§3.2, §10 PR 1, §11, §12). **a2** an outcome starting one clip on one rig at two composed rates is refused by name, equal rates one playback; tested in both draw orders beside a shorter posing clip (§3.2, §10 PR 1). **a3** qualifying rigs authored at opposite starts are refused by name, like the locks; a door without a record starting at its bind pose is a new Declared difference (F8 starts it at its closed endpoint), with the archive test printing each such door's deviation and reporting one above 1 mm before PR 1 merges (§3.2, §10 PR 1, §11, §12). **a4** a restored support must be a triangle of a `Deck` or `Hull` object, never `Grid`; the endpoint allowance kept; a forged grid-top support refused beside the legal changed-endpoint restore (§2.4, §10, §11). **a5** an Opening entered at `K` bounds an arrival's `disp` by the plan's final-step bound `⌈v² ÷ (4E)⌉` s-units, proved for both branches of `n_r` and needing none of the overwritten plan (the C2's 600,491 s-units, 0.167 mm); a forged 50 mm arrival refused, a genuine and a zero-travel arrival accepted (§6.3, §10, §11). WP-P5 uses `max(60v, ⌈span/6000⌉)` s-units. **a6** a zero-travel stop keeps its starting distance exactly, which may lie inside (i)'s `δ_h` band when the cast counted that triangle; the next cast applies (i) again; the 0.5 µm fixture added (§6.3, §10, §12). **a7** §7.3's execution follows §6.2's order — an order for the end already targeted is `APPLIED` with its lock change before playability is checked; tested through the ABI with a redundant open-and-unlock on an authored-open unplayable end and lane-receipt recovery (§7.3, §11). New Declared item: a door without a record starts at its closed endpoint (a3); amended: the Phase 1 contracts row (a1–a3) and the box cast's skin row (a6). Owner questions unchanged |
| 39 | Astra (`out/review/f8-brief-astra39.md`, whole brief) | 5 (1 P1, 4 P2) | Revised (r40). Astra confirmed the numbering against merged F6 and #105, the pack counts (4,726,803 and 5,197,910 triangles), the grid closure, the lift plans (298, 418, 268 ticks), the gait conversion (432,000,000 sprint v-units), round 38's seven changes, the no-push scope and Part B. Each finding was checked against the code first: `box_cast` picks the axis with the latest binary64 entry (`contact.rs:141–186`), so equal-but-misrounded entries pick an arbitrary normal; `PlayFragmentAt` redraws a reversed call's outcome and resumes at the nearest frame by pose (`SCVehicle.cpp:530`); `bOpenedBySensor` stays set until expiry (`SCExploration.cpp:458–462`). None declined. **a1** a structural cut, not another patch: the lift's ground-contact box cast runs **entirely in exact integer arithmetic** (`contact::box_cast_exact`) — in the ship's frame, where the box is axis-aligned and the leg runs along one pack axis, on candidate triangles carried by F8-7 and rebased on the box's lower corner; entry and exit fractions as exact rationals, the winning axis (ties: the triangle's normal, then a fixed order) and the `−0.1` filter (`100 (a · e_k)² ≥ |a|²`) all exact, widths proved below 2²⁵² so one `I256` holds every product; round 37's widened and narrowed binary64 tests and their fallback, and round 36's binary64 slab cast, are deleted; clauses (i)–(iii) become exact (a 0.5 µm start is now detected deterministically). Cost from the C2 data (a throwaway scan of the prepared `c2_hangar` pack outside the repo): 142 of the hangar's 361,188 triangles meet a 20 × 20 × 11 m box around the pad that contains the hold → pad sweep, well under a millisecond, and the cast runs once per departure, not per tick. Review r37's `t = 1` and r39's face-entry fixtures, exact ties and seeded casts are oracle-equality tests (§4.5, §6.3, §9.3, F8-17, §10, §11, §12). **a2** every complete outcome of a reversible call must play the same clips at the same composed rates (one effective playback), else refused by name; measured on the decomposed C2 and Golem packages (throwaway scan): every door fragment and tag has one option per bound rig, so every door call there has one outcome. The same scan **corrects round 38's row**: the Golem's shared `Open`/`Close` clips (its root-owned panels, fuel port and storage door, and its weapon racks) close at fragment speed −1, so they play backward and close like a reversible door; round 36's inert close applies only to a shared clip closed at a positive rate (§3.2, §6.2 credit scope, §12 trigger corrected); tests: competing transition clips refused in both catalog orders, a −1 shared close reversible and a +1 one inert (§3.2, §10 PR 1, §11, §12). **a3** restore requires `support_vel` to equal the transport where it is structurally known: zero on the walker's own frame's fixed geometry, the lift's `disp` along its axis on its own ship's carriage; other members keep the per-axis limit; Astra's one-field mutation refused (§2.4, §10, §11). **a4** a door whose playback and completion ticks coincide in both directions must have `credit = ccredit` in every row (the two are formed by the same arithmetic from equal inputs); the forged `0`/`59` row refused beside the reachable asymmetric reversal (§6.2, §10, §11). **a5** the sensor guarantee now reads as the runtime behaves: an order that opens a door with no sensor mark is never undone by a sensor, while a close and an open before a sensor-opened door's window ends leave the mark and the window's end closes it; the sequence tested through expiry and restore (§6.2, §10, §11). New Declared items: none; amended: the shared-clip row's trigger (positive close rate only) and the box cast's skin row (exact cast). Owner questions unchanged |
| 40 | Astra (`out/review/f8-brief-astra40.md`, whole brief) | 6 (1 P1, 5 P2) | Revised (r41); **the last whole-brief round** (the note above). Astra confirmed the numbering against merged F6 and #105, the pack counts (4,726,803 and 5,197,910 triangles), the lift plans (298, 418, 268 ticks), the 432,000,000 sprint v-units, and that round 39's support-velocity, equal-credit and sensor-mark corrections hold. Each finding was checked against the code first: locality admits a candidate by its AABB only (§4.4); `PlayFragmentAt` freezes a rig's conflicting playbacks (`SCVehicle.cpp:499`); the playhead advances by a binary32 `DeltaSeconds × Fps × Speed` (`SCVehicle.cpp:643`), and a binary32 re-implementation of Astra's door reproduces 32 frames against F8's 33 ticks. None declined. **a1** the exact cast's widths are derived from the admitted environment extent (±2²⁵ mm) and F4's carry, not the swept box: coordinates below 2⁵⁰ s-units, comparisons below 2²⁹⁷, so the cast uses a 384-bit integer (`I384`) instead of round 39's `I256`, which Astra's admitted pair overflowed (260 bits); that pair is an oracle-equality test in both triangle orders, its shortened travel 130,906,683,586 s-units (§6.3, §9.3, F8-17, §10, §11). **a2** a shared clip is classified by the ends both signed calls reach: opposite signs make it reversible (exact reversal credit when the magnitudes are equal too), equal signs make its close inert; all four sign pairs tested through extraction, the close's receipt and doorway collision; the Golem's `+1`/`−1` clips stay reversible (§3.2, §6.2, §10, §11, §12). **a3** restore requires the gate and `at`'s landing doors settled closed throughout Moving and settled open in Open; a forged deferred gate in Moving refused beside a valid deferred close in Closing (§6.3, §10, §11). **a4** `dir = 0` requires the lift at its rest stop and offset (only a departure writes `dir`, always ±1); the one-field mutation refused, pre-departure calls and cancellations at rest accepted (§6.3, §10, §11). **a5** on any vehicle, two `door` apertures sharing a qualifying rig must have non-conflicting scopes across their door calls, else refused by name at prep; measured on the decomposed packages (throwaway scan outside the repo): the Golem's seven root-rig apertures each have their own scope and the C2 has no rig with two door apertures, so both pass; same-scope and disjoint-scope pairs tested (§3.2, §10 PR 1, §11, §12). **a6** door ticks keep the exact ceiling, and the runtime's binary32 frame advance is a new Declared difference beside round 37's body-clip one; both results (33 and 32) pinned in the runtime-oracle comparison (§3.2, §10, §12). New Declared item: door ticks by the exact rule (a6); amended: the shared-clip row (both signs) and the Phase 1 contracts row (a5). Owner questions unchanged |
| 41 | Astra (`out/review/f8-brief-astra41.md`, confirmation round) | 4 (3 P2, 1 P3) | Revised (r42); **the last brief-only edit** — no further brief review round; the PR 1 and PR 2 code reviews take over, and design issues met there are answered in that PR with the brief updated alongside (the note above). Astra confirmed round 40's a3 (doors settled by phase in Moving and Open) and a4 (`dir = 0` only at rest) against the phase machine, a6's binary32 increment (0.375 frames, 32 frames against 33 ticks), and a1's widest pair (both face hits, the 260-bit comparison, the shortened travel 130,906,683,586 s-units). Each finding was checked against the code first: a door call cancels and unsettles every other door whose channels its clips drive, whatever the scopes (`ClipDrivesDoor`, `SCVehicle.cpp:302`; `:575`). None declined. **a1** the shared-rig check also refuses two `door` apertures whose door clips drive a common bone channel (rotation or position); measured on the decomposed Golem package (throwaway scan outside the repo): its root-rig door clips drive 21 channels, none shared, and the C2 has no rig with two door apertures, so both pass; a shared-latch pair refused beside an independent-channel pair (§3.2, §10, §11, §12). **a2** the unequal-track refusal covers every reversible call, a shared clip opened at `−1` and closed at `+1` included; that sign pair added to the 90/60-frame fixture (§3.2, §10, §11). **a3** the inert close is kept; its mid-stroke timing with unequal rate magnitudes is declared (the runtime finishes at the close's speed: open end on tick 45 against F8's 60 for `−1`/`−2` after 30 ticks), both ticks pinned, equal magnitudes identical (§3.2, §10, §12). **a4** the width proof now uses §4.4's span, `2 · 2²⁵ + 2e_q < 2²⁶ + 2²⁰ < 2²⁷` mm (the swept box may start outside the section); `I384` still holds every product (§6.3). New Declared items: none; amended: the inert shared-clip row (unequal-magnitude timing) and the Phase 1 contracts row (shared channels). Owner questions unchanged |
| impl PR 1 | Implementation (Claude, `wp/F8-capsule`) | 22 | Design issues met while implementing PR 1, each answered here and in the code. **i1** the cross-section rule's lift clause can never bind alone: an admitted lift's `MaxSpeed` is at most 10 m/s = `V_sup`, so `V_sup ÷ 60` is always the larger step; §10's "a lift one step too fast for the crouched leg gap" cannot be built, and is replaced by the fastest admitted lift passing with the Player beside the `V_sup` clause's own edge (§3.4, §10). **i2** the vehicle extent (±2¹⁸ mm, every contact point) narrows WP-F4's hull admission (2²⁸ mm): two F4 contact tests built 1 km and 80 km synthetic hulls and are rebuilt inside the extent (the 80 km needle's near-parallel triangle stays within the 2⁻²⁰ rad skip angle, the triangle in the environment's ±2²⁵ mm), and F4's 2²⁷ mm hull box is now refused at admission by F8's extent, F4's own bound kept as a defence. **i3** "every `Grid` object closed" is applied to vehicle sections only: the membership volumes are ships' (§5.2); an environment's grid is its `interior` grid, and F4's tests use open `Grid` planes in environments (§3.5). **i4** the fixture migration (`uc_rules::interior::with_inert_interiors`) gives a vehicle one seat row per `Seat` pose (one tick per body-timed action, the exit at the seat), since §3.5's coverage refuses a `Seat` pose without a row; the built-in bundles have none, so they stay "empty lists". **i5** `Requirements` gains an `environment` list (`(interior, 1)`); the walker's `(actor, 1)` waits for PR 2's walker kind. The provenance sequence (§3.6) is one record path per actor field (57) and one per interior row (grid, apertures, lifts, sensors, links, ladders, seats). **i6 (decided by the coordinator, 2026-12-02)** the shared extractor finds **no container grid** in `hangar_xltop_001.socpak` (`c2_hangar`) or `hangar_smltop_001.socpak` (`golem_showcase`): §3.2's "the `c2_hangar` hangar (`hangar_xltop_001`) … −9.81 m/s² … `WholeFrame`" does not hold on LIVE 4.10.2; the route hangars (`hangar_xltop_001_lorville`, `hangar_lrgfrnt_001_rest_occu`) do have one, equal to their world frames'. Without a world, `c2_hangar`'s hangar frame therefore has no grid, and a walker leaving the C2 there would take no gravity: Decision: F8's walking and lift exits are met in the prepared route and clearance scenarios, whose hangars have grids; in the gridless showcase scenarios the interior still carries the doors and lifts as written, but walkers cannot be created there in PR 2 (a declared Phase 1 limit: no walker without a gravity-bearing frame, §12); F8 invents no gravity, and §3.2's environment grid row is corrected. **i7** §10's "a radius below 10 mm" names no §3.4 bound; it is covered by the stance radius's 150 mm floor (a 9.999 mm radius refused by name). **i8** the door tick bound (600, "longer than any ship door clip") does not hold: the C2's rear ramp, front doors, front ramp and front hatch play 1,000 ticks (500 frames at 30 fps) and `hangar_xltop_001`'s top door 3,000; the bound is 7,200 ticks for completion, playback and a seat's rig-timed actions (§3.4, §3.6, §6.4's `k − since` bound, §11). **i9** `IdlingPeriod` shared the 600-tick wait bound, but the C2's is 120 s (7,200 ticks); carried and unused, it is bounded at 36,000 ticks on its own. **i10** the runtime reads a proximity trigger as `offset ± extent` (`SCImportJob.cpp`), so the C2's eight triggers have half extents of 1 to 6 m (the brief's "1 m box" read the 1x1x1 class name); the half-extent bound is `[50, 24,000]` mm. **i11** the Gladius's pilot seat has an empty `Select` fragment, so the runtime has no route there; the writer refuses a seat with an incomplete route by name, so the Gladius (in no scenario) is measured up to its seats (its doors pass the role sweep and every door rule) and is not packable in Phase 1. (Changed since: the fragment is authored and empty in the game's data, `ctrl_Gladius+Select`, the only empty Select of the 51 there. By its name the Enter clip, `aegs_gladius_pilot_enter_combat_sq_01`, already ends in the pose to fly in. A Select or Deselect that plays nothing is an action of 1 tick, in the writer and in `FSCSeatRuntime::RouteActions`; a seat without the fragment is refused as before. The Gladius packs.) **i12** a rig without clips of its own plays other entities' clips that bind it by shared bone names (`PlayFragmentAt`'s own-clip preference falls back to every binding clip; since WP-D1 to the vehicle's clips only): the C2's four lockers and two bridge doors are such runtime doors, which the writer's own-clip lookup had left `other` with frozen geometry; a door unit now takes its rig's first runtime interaction's fragment when its own clips name none, and bakes its endpoints from those clips (a completion tick of 0 where no played clip keys a bone of its collision); a rig of this kind with neither door data nor an aperture of its own gets one (five on Green Glade's exterior, 132 → 137 apertures, by the role sweep; since WP-D1 there is no such rig there, and since WP-F2 every part without door data has its aperture by its runtime door alone: `docs/pu/simulation-pack.md`), so the prepared packs' open-endpoint counts grow from §3.4's table: the C2 4,840, Lorville 4,518, the rest stop 2,958, Green Glade's exterior 137 apertures; `phase1_route` holds 5,199,614 contact triangles, still a 104.0 MB walker index (2026-12-29: the C2 71,293, 1,176 more open ones, since the exporter finds the Open and Close clips of its component doors, a locker room and a bathroom (WP-D1); Green Glade's exterior 4,730,923, 4,120 more closed ones, since an entity's `.cga` or `.cdf` has a mesh file of its own and so its own colliders; Lorville 257,024 and the large hangar 131,628, since first-aid boxes and item kiosks no longer open by another part's clip (WP-D1); `phase1_route` 5,131,937, `phase1_clearance` 5,203,230 or 104.1 MB). **i13** a root-owned door with no collision (the Golem's personal storage door) takes its least qualifying rig's origin. **i14** the seat and ladder writer's readings (§12); the C2's floor panel Exit Ship row is not an interaction link and is not a call source (§3.2's lifts row corrected); a gateway's `arrived` bits come from `Arrived at <n>` links with a close verb only, any other verb refused; reported before PR 1 merges: the Golem's entry door, a record-less door, deviates 1.414 mm between its bind pose and its baked closed endpoint (r38-a3). **i15** an environment's doors are fixed in Phase 1 (§6.2, §11 "hangar doors fixed"), and Green Glade's exterior holds runtime doors that no row can represent (a rig without clips of its own that binds two other doors' clips by shared bone names, so the runtime draws either endpoint): the refusals that keep one row faithful for the rules apply to vehicles; in an environment such a door is written `other` (fixed at its initial row) and listed by the archive test, which accepts it in the role sweep only when listed. **i16 (review round 1, Terra finding 4)** i12's "its rig's first runtime interaction's fragment" left a rig's other door interactions without a row: an instance is one aperture with one fragment, so a rig the runtime makes a door of for a second fragment (two fragments' clips binding it by shared bone names, or a root fragment on an instance with an aperture of its own) has motion no row carries. Every collected `(rig, fragment)` interaction must be a unit's (the rig among its rigs, the fragment its own or an [equivalent reversible call](../pu/simulation-pack.md#contact-sources) on a vehicle); otherwise the writer refuses a vehicle by name (the rig, the fragment and joint, the rig's apertures) and, in an environment (i15), writes the rig's doors `other` and lists them, the role sweep accepting a runtime door without a row only when listed. Measured: no such interaction in the C2, the Golem or the five scenario environments (their role sweeps passed before the rule). **i17 (review round 1, Terra finding 5)** the composed rate `F.Speed × SpeedScale` of two finite binary32 values can overflow to infinity, and `0 × ∞` is NaN; such a rate is refused by name like a rate of zero, and the exact ceiling is total: 0 ticks for a zero-length clip at any rate, one tick when `fps × |rate|` exceeds every representable denominator (a finite `2¹²⁷` at 512 fps), none beyond `u64`. **i18 (review round 2, Terra findings 1 and 5) what one aperture can carry**: an object rides one aperture with two endpoints, so (a) **an object that two moving apertures move** — two doors of one rig keying one bone's rotation and translation, or an ancestor and a descendant of it, both passing the shared-rig rules; or a door and the landing gear — has a pose that depends on both, and (b) **a door whose open and closed endpoints key different channels of its collision bones** (a two-clip door whose open clip keys only a light while its close clip keys the leaf) leaves that channel where the door's history put it, since the runtime holds every finished playback (`EvaluateClips`); both are refused by name on a vehicle and, in an environment (i15), written `other` and listed. The writer decides the geometry a door moves from both endpoints, never the open one alone. Measured: neither occurs in the C2, the Golem or the five scenario environments. **i19 (review round 2, Terra findings 2–4 and 6, Kimi findings 1–4) the runtime as read**: an exported skin-helper alias (an identically named descendant) receives no channel (`SCMeshImporter.cpp:164`); a clip whose moving channels all return to their first key is cyclic and its positions are deltas about the receiver's bind (`SCAnimImporter.cpp:121`, `:321`); complete outcomes are compared on the resolved pose (the rotation relative to its source's `start_rotation` about the bind, a cyclic position as a delta), not the raw keys; an option weight is the runtime's binary32 (`1e-50` is 0); a reversible shared clip's open call is held to one effective playback like its close; the shared-rig rules read the calls the runtime plays (a reversed door's close-tag clips are not among them, `ClipDrivesDoor`); and an environment pair that breaks them is written `other` and listed, not left `door`. **i20 (review round 3, Astra and Kimi) the runtime as read, continued**: a root door's relevant bones are, per rig, the collision its door calls' selected clips pose (its own clips by owner preference included), so the Golem's personal storage door, which poses none, completes in 0 ticks and plays 66; a clip binds a node through the sidecar bucket of the node's CRC32 (`0x%X`), the variant ranked by `ProvenanceScore` with its 1,000 for the exact node name; root fragment identity is case-insensitive (an FName); a shared clip played forward by one selectable option and backward by another is refused (the draw would decide whether the door closes); i18's one-object-one-aperture rule follows an instance onto a moving parent's helper; a door on several rigs stores the rigs' origin (r23-4), never its collision's centre; a sensor opens its linked rig's door, a door record or not (`DoorForRig`), and an item-port link resolves a nested port by its slash-joined path; a seat needs all seven actions, its rig is animated as `HasSeatAnimation` decides and then plays each tag as `PlayFragmentAt` does (another entity's clip included; since WP-D1 the vehicle's only), an animated rig with no option for Retract or Deploy refused, and its exit end is composed on the attachment's unrounded frame and rounded once; grid closure is counted after dropping zero-area triangles; the actor's slope and clearance rules and the stored quaternions' canonical form are the section codecs', their operands being one section's; and the deep check compares the configured `ActorClass` with the actor section's id. Real data: the Golem's storage door row (66 → 0 completion ticks) and the C2's and the Golem's seat exit ends (sub-millimetre) change; the scenarios were prepared again. **i21 (review round 4, Astra and Kimi) the runtime as read, continued**: collision hung on another instance poses the chain that carries it: a door's completion counts the clips that move a helper a child's collider hangs on (followed through child and container attachments), its unit's bones growing by that helper and its ancestors after placement, and the door analysed again with every rule that reads its bones (its endpoints do not depend on them, checked); a clip binds a rig only through the tracks `DeriveBinding` keeps (`SCAnimImporter.cpp:217`): a node whose selected variant has neither a rotation nor a position channel takes none, another variant keying it notwithstanding, and a selected channel failing the importer's checks (values and key times, a listed source with a valid timing, keys within its animation, the animation within its clip) discards the clip's whole binding to that rig, so such a clip makes no door, rig or option; a fragment's speed for a clip is every animation entry whose name equals the clip's case-insensitively (an `FString`), the last finite one winning; the untargeted landing gear poses every rig it binds (`AppliesTo`), so i18's one-object-one-aperture rule counts it on an instance with a door of its own too; i18 follows an instance onto a helper only where the parent's door actually moves that helper (a fixed bracket beside a door's leaf carries no motion), and a node a fixed `other` aperture and a moving one both key rides the moving one; a root door's rigs are the rigs `CollectDoors` makes its door, whichever clips bind them (a rig that opens with its own clip and finds no close is one row without a playable close); a door with a record that starts closed and has no close option rests at its bind pose (`ApplyDoorRestPoses` plays nothing), which is its closed endpoint, the record-less door keeping its declared one (r38-a3); a door sends item-port links only from a valid door record (a record-less door stays a target); carriage riders are matched by `(interior, entity id)`; a seat route needs an entrance the seat runtime keeps (an enter and an exit interaction, skip states it plays, a supported gateway sequence, transition attachments that are the seat's) and actions with an animation (an empty name or `None` is the `FName` none: the Golem writes `skip_state: "None"`). No new refusal. Real data: the C2's two bridge doors (`Door_RN_NoRoomConnector_Template` and `-001`, apertures 9 and 10, i12's rigs playing the lockers' clips) each carry a door-control screen on the locker-door node their clip moves, and now complete in 220 ticks each way (was 0; playback 220); the Golem and the five scenario environments re-export byte-identical (the Golem's powerplant panel, which carries the cooler on its slider, already completed with the clip that moves it); `c2_hangar` and `phase1_route` were prepared again. **i22 (confirmation round, Astra) i18 and i21 as carried**: each node and each attachment carries the set of moving apertures that actually move it (its own door only below a node that door keys; the landing gear and the root's doors only through their clips' surviving tracks on that rig, never a bucket the importer discards), and an object rides the one aperture in that set, else is refused (vehicle) or written `other` (environment): an instance door's bracket the gear turns rides the gear, and a door hung on it is moved by both; under a moving frame a fixed `other` aperture holds its initial transform and never takes the node; collision hung on another instance is resolved before any door is analysed (the placement's own attachment rules: a child's parent port or entity and node, a container's, a placement's `parent_attachment` when it resolves), so a door's rigs agree on completion with it, `retime` remaining as the check after placement. Real data: unchanged from i21 (the seven sources re-export byte-identical to the packs prepared then) |
| impl PR 2 | Implementation (Claude, `wp/F8-motor`) | 15 | Design issues met while implementing PR 2, each answered here and in the code. **i23 the narrow phase's nomination** (§4.5): the hit time is nominated by the minimiser of the whole segment–triangle distance over `[0, 1]` — §4.5's own second rule for the bracket's verified upper end (bisection on the sign of `d · ∇D`, 48 halvings) — with a Lipschitz cut (`D(t) ≥ D(m) − |d| · |t − m|`, so a triangle is dropped as soon as the remaining interval cannot come within `r + 2δ_h`) and an early stop at the first verified point; the closed-form feature list only ever nominated a time and never entered the contract (§4.5: "no bound on the error of a time is claimed"), so the four clauses, the bracket on `P(s)`, the start classes and the oracle are unchanged, and the normal is the whole distance's closest-point direction at the reported time, which is the nominating feature's normal there. Fewer code paths (no per-feature validity intervals, no sphere-case feature list) for the same contract; the cost budget (§10, 25 µs per walker-tick) is to be measured against it. **i24 a settled row keeps its stroke's `since`** (§2.4, §6.2): settling zeroes `credit` and `ccredit` but keeps `since`, so a door that has opened and closed again differs from its initial row (`since = 0`) and keeps its sparse entry; equal states still have equal bytes, and the publication's `UcAperture` lists it (target closed, settled). Kept as specified: resetting `since` at settling would make `since` a function of history no row could check, and §2.4's rule is about rows, not about whether a door has moved. **i25 the opposing pair in the sweep too** (§4.5 clause (i), finding r12-5): `F` admits the farther wall of an opposing pair `ε` = 3 s-units, so a response may creep that far toward it; the next sweep's touching rule must agree, or the walker is refused at `t = 0` by the very residual `F` accepted (a corridor of two touching walls stalled). The sweep's touching rule therefore applies the same pair rule (the farther of two antiparallel touching faces of one query, by `δ` then key, admits its allowance plus `ε`); one predicate still decides, now stated for both. **i26 a coplanar seam in the lower touching band** (resolved: the plane cover, §4.5): a walker whose axis is within the lower touching band of a triangulated wall (`r − 0.5 mm < δ < r`, reached only through an allowance) meets the seam edge of the coplanar neighbour as a swept hit when its distance reaches `r`, with an edge normal slightly against the travel, so it is slowed at each seam until its own slide takes it back to `δ ≥ r` (between two such walls `2r` apart, stopped); the brief's tests use single-triangle walls (review r12's corridor) and PR 2's corridor test does too. Resolved by **the plane cover** (§4.5, a fourth start class): a touching contact whose normal is within a sine of 10⁻⁶ of its face normal is a face contact, and every other triangle of the query lying in its plane (each vertex within 1 µm) that is neither penetrated nor itself a face contact is covered — neither swept nor a contact — since the face contact already bounds the distance to the whole plane (the covered triangle's distance is at least the plane's less 1 µm, never below `r − 0.5 mm`). Per plane rather than per shared edge, so T-junctions and coplanar pieces of separate objects are covered alike; order-independent; the corridor test now uses walls with seams every 250 mm and a seam fixture runs at five heights in the band (§10). **i27 the cost, per walker-tick** (§10 "Cost"): the measurement subtracts the ship's own tick (its flight and contact steps with no walker, about 9 ms on the C2 in `hangar_xltop_001`), which is not walker work; the motor's fixed work was cut without changing any outcome (one ship index per pass over the walkers instead of a scan of every entity per walker, the commit check skipped for a walker Phase A did not move when no carriage moved, a box cull before each narrow-phase evaluation whose gap exceeds the reach, and a step's memo of the grid containment test): 28 → 19–21 µs median and 33 → 22.5–24.4 µs p99 (Windows, release), the corpus and the walk counts equal. The remaining fixed cost is the ground probe (about 6 contacts a probe on the real meshes, each a 48-halving bracket) and the contact-set gathers.  **i28 the Golem's pilot exit end lies outside its own section** (§8, §5.3; resolved by i29): `scenario-start` (`uc_rules::walk::start`, §8's steps on the vehicle pack alone) grounds the C2's pilot seat (`child/25:CRUS_Starlifter_SCItem_Seat_Pilot/pilot_sit_pos`: feet `(34,802, −261, −1,651)` mm, facing 180.003319°, support `(263, 0, 62)`, the first tick landing on it), but the Golem's `child/3:DRAK_Golem_SCItem_Seat_Pilot/pos_sit_pilot` exit end, `(7,865.022, −32.118, −991.328)` mm in the Golem frame, has **no triangle of the Golem's section below it within 5 m** — the nearest are its body and entry door 1.6 m above — so its start is refused ("no floor within the step span"): the exit puts the pilot outside, below the hull, on whatever the ship rests on. §8's Golem starts (`phase1_route` migrated, `golem_showcase`) and §5.3's "prepared start grounded under the Golem's grid" therefore cannot be met as specified; grounding the start on the placement's environment needs the resting transform (`placement::resting`, F7's rule) and changes §8's "against that vehicle's own section", which is the coordinator's call. (Resolved by i29.) **i29 seated starts and the seat exit** (§8, §5.3, §12, §16 B1; the coordinator's decision on i28, the owner's ruling of 2026-12-03 on the exit): a `start_seat` starts the player **seated** (`player.start_mode` `seated`, the default; `standing` creates a walker at the exit end): no walker exists at prep time, and prep validates the seat only — its full pose id, a **pilot seat** (`vehicles[0]`'s saved seat record a driver's: the packs carry no role, so this half is `SCPrepareDeep::StartSeatProblem`, run by prep on the level it saved, whose digest the deep check then binds) and its exit route (the `interior` seat row) — with **no floor required** under the exit in the vehicle's own section. §8's strict derivation (support, first tick, facing) applies to a standing start and to a seated start's `exit_witness`, which `c2_hangar` keeps (its C2 pilot exit lands on the C2's own deck: feet `(34,802, −261, −1,651)` mm, facing 180.003319°). The record's `player_start` gains `mode`, and its `feet_mm`/`facing_udeg` are present exactly for a standing start or an exit witness. **The exit at runtime** (`World::seat_exit`, `walk::start::exit_pose`; Part B's `UC_SEATING` release creates the walker there): the player may leave the seat at any time and the exit is **never refused for want of a floor or of gravity** — the walker's frame the ship's unless the capsule at the exit meets §5.2's exit condition (then the parent's), its contact set its full one at the ship's pose as the session holds it (no rest rule: F7's is not needed), its feet on the floor the initial support query finds within the step span where gravity pulls toward −Z (the first tick grounds it), else the exit end rounded to the millimetre and airborne (it falls, or at exactly zero gravity — the canonical value the motor reads, no threshold — drifts: Declared, §12, EVA reserved in §16 B1), its velocity **the exit point's transport velocity** (the exit point at rest in the ship's frame carried into the walker's frame by the walker relocation's carry: the ship's velocity plus `ω × r`; zero in the ship's own frame), its facing the exit's forward axis carried; refused only for the seat's own data, a pose or velocity beyond a walker's (±2²² mm, ±100 m/s per axis), a vertical exit axis or a blocked exit (SeatHold). The airborne law at zero gravity is checked well defined (`vel ← vel + 0`, no probe, no division by `g`). `phase1_route` migrated to the Golem (seated in its pilot seat), `phase1_clearance` added (seated in the C2's), `golem_showcase` seated in the Golem's; the first-person source-load rule enforced (`FUCScenario::Parse`, `scenario-verify`). Tests: `tests/walk_exit.rs` (the Golem landed on a pad lands on it; hovering in gravity falls and lands; moving, the transport velocity exactly; zero gravity drifts at constant velocity for 120 ticks; each through a checkpoint and restore mid-run; an exit onto the ship's own deck), `scenario_verify` and `SCBridge.Scenario.PreparedStart`. On the recorded `phase1_route` bundle (`walk_real.rs` `golem_seat_exit_on_its_pad`): the Golem at its resting transform on Green Glade's exterior pad (gear clearance 1, 8, 8 mm), its pilot seat's exit end blocked by its own closed entry door until that door is opened (found by the blocking faces' aperture, as Part B's exit opens its gateways), then a walker in the exterior frame, airborne at rest beside the Golem — that frame has no gravity (§5.3), so it drifts. The coordinator relayed from the EVA research (2026-12-03) that the runtime takes a zero-g-only entrance in space where one exists (the Golem's `PilotSeatEVA`); the canonical exit keeps the packed gravity route's pose (§12, Declared; the EVA package packs zero-g routes, §16). **i30 the contact gate's placement half** (§8): the game does not yet spawn ships at their placements — the scenario loads the pilot's vehicle where the viewer puts it (F9 places identities) — so the PIE half loads a non-pilot placement's ship in place of the pilot's through `UUCScenarioSubsystem::LoadPlacement`, which sets the placement binding (`ASCVehicle::ScenarioPlacement`, also set on the pilot's ship at load); the pose witness compares the observed root with the placement's resting transform (`uc-bot --resting`, every placement of that vehicle computed so the selected one is shown distinct) and its gear points with the environment's surface, and refuses before any probe when a spawn does not rest the ship on its gear — the F7 finding §8 anticipates. **Measured** (2026-12-03, `contact_gate.ps1 -Scenario phase1_clearance -Vehicle CRUS_Starlifter_C2 -Environment 2`): the rules' outcomes equal on Windows and Arch, the streamed levels the record's, the binding the selected placement 0, and the pose witness refusing — the loaded C2 stands 959.7 mm from its resting transform on pad `4cb68bf3-…` (`(−106,500, 0, 20,518)` mm, gear clearance 16, 1, 1 mm), the viewer's placement about 0.95 m lower, at 0.000° — so no probe runs: **reported to F7 before PR 2 merges** (the scenario's spawn does not rest ships on their gear; the gate's probes on placed ships wait for a spawn that does). The **negative case** (`-Environment 1 -OverridePilotActor`: the Lorville run handed the pilot's actor) refuses before any probe on the binding (bound to placement 0, not 1). **The Golem** (`-Vehicle DRAK_Golem -Environment 0`): `LoadPlacement` loads and binds placement 2, and the pose witness refuses (the viewer leaves the ship about 4.15 km from Green Glade's pad and 170° off its heading: it does not place loaded ships at their pads at all), the same F7 finding. **i31 two readings the §10 fixtures settled** (review r1 of PR #107 round): (a) **the step-up's rise** (§4.3 "Accept") is compared with the height the edge needed **above the capsule's lowest point** (the edge's height above the support less the leg gap `g`), not above the feet — the implementation had compared it with the feet's climb, so review r17's slab at 1,800 mm ending at `x = −345` mm stranded the walker (the slab lowers the rise to about 189 mm, under the 590 mm climb, though the body clears the box by its leg gap); fixed, the slab fixture now steps onto the box (365 mm from the slab's edge) and the −245 mm slab is rolled back by the settle's obstruction, as §4.3 says, every other outcome unchanged; (b) **grouping's time tolerance** (§4.6: within 10⁻⁶ in time and 1 µm in contact of the group's first) is a fraction of the probe's span, so supports 0.75 µm apart join a group only under a span above 0.75 m: at the Player's airborne span (about 0.34 m) decks 0.75 µm apart are separate groups (the top one wins whatever the ordinals); §10's six-assignment fixture uses decks 0.3 µm apart for the joined pair and keeps a 0.75 µm case asserting the separate groups. **i32 review r1 of PR #107** (Terra): the point-triangle and crossing tests certified with an exact fallback (a long, thin admitted triangle had put the closest point millions of millimetres off — §4.5's required hit, now an oracle case), the seat exit grounding the walker on the floor it finds (`World::exit_walker`), restore's signed range checks (`i64::MIN`), the final feet bounded, the resting witness's buried-gear search up to the root, and the stale §10/§12/B5 text. **i33 review r2 of PR #107** (Terra): the certified fallbacks' exact grids scaled to their inputs' magnitude and the motor's and tread's callers rebased to millimetres (a 40 m floor in s-units had overflowed `i128`); the seat exit's floor selected among candidates whose transport is within `V_sup` and its `support_vel` the motor's own previous-tick transport (§8 brought in line with §4.6); the resting witness's buried test by an object's surface crossings, winding-free — the real packs' windings face the other way from the fixtures' (the C2 hangar's elevator doors and floors cross the vertical with the top face wound downward), so a facing rule refused the C2 on its pad — and the seated prepared records in §10. **i34 Kimi's review of PR #107** (round 1, each against this brief): the lift box cast's box projections `a_m w_m` and speed `a · d` formed in `I384` (§6.3's widths: they reach about 2¹⁴⁸ and 2¹⁴¹); the transport's geometry leaving out a carriage only when its displacement vector — axis and signed offset — is the support's (§4.3: everything outside the support's rigid part); a reacquisition probing the grounded span down to `f₁_z − g` (§4.6); an obstruction met going down giving its support from every physical face within `r + 2δ_h` at the reported hit pose, the least passing key (§4.6 step 4, findings r29-3, r30-3; §10's translating plate now a fixture), its airborne crossing taken with the feet at that pose (on the C2 cost run `walk_blocked` 1,555 → 1,475, the rest unchanged); §4.5 step 4's single most violated direction when the refused normals cancel; the game requiring `UC_CAP_WALK`. **The index** (§4.5 "a separately bounded index"): the leaves stored 12-byte keys while 4 were charged; they now store the 4-byte indices this section specifies, as ordinals of the section's triangles in key order, decoded through **one table per section** (each object endpoint's first ordinal, 8 bytes an object, and a block index of 4 bytes per 16 triangles), all counted: `phase1_route` 94,019,680 bytes against `20 N + 32 T` = 102,590,100, `phase1_clearance` 95,096,940 against 103,992,536. **Open**: the table is outside the bound's proof (trees `≤ 20 m − 32` for `m > 8`), so a section of about one triangle per object would exceed `20 N + 32 T`; the real sections average about 24 triangles an object (Green Glade 193,889 objects, 4,726,803 triangles). **Resolved (coordinator)**: the registered bound gains the tables, **`20 N + 32 T + Σ (8 (O_s + 1) + 4 ⌈N_s ÷ 16⌉)`** over the sections (`O_s` a section's object endpoints, `N_s` its contact triangles); admission is unchanged (the tables are counted, not limited); §4.5's bound and §15's row say so, and the index-build gate measures against it. **i35 Astra r3 of PR #107** (each checked against this brief, each with its test first): the seat exit's `support_vel` the floor point's velocity at the feet from checkpointed state (review r2's previous-tick transport needed the tick's pose cache, which no checkpoint holds, so a restore just before an exit changed it; §8), each candidate floor tested at the feet it gives, the position bound on the final feet only, and the query and creation one step (`World::exit_seat`); Phase A's velocity from `vel − v_sup`, the achieved `v_T` recomposed (§4.5 step 4); one exact integer-edge normal for walkability, the tread and restore; entry passing over a ship out of reach in the walker's frame before its link is used, the parity ray's bounds within the grid's box; entry checked from a ship frame when no exit is due and only the first containing ship tried (§5.2); fixed geometry moving with a parked support carriage in the transport sweep; the grounded inertia step on the full relative velocity (§4.3); the opposing-pair rule over the whole contact set in the sweep as in the solver; real floors and ceilings in the solver's roundings and fit's neighbours; the step-up only at a hit on a member at rest relative to the support (§4.3 "When"); the position bound cutting Phase A's result before the commit check and the ground step (§9.2); exact rational crossing heights in the burial parity (§8); `scenario-verify` reading the definition's start as `FUCScenario::Parse` does; the game's FTZ | DAZ walking automation (`UnrealCitizen.Sim.FpModeWalking`); prep's pilot-seat check on the indexed child; the index gate against i34's amended bound with an object-heavy fixture. **i36 Astra r4 of PR #107** (each checked against this brief, each with its test first; twelve fixed, one left): supports reconciled with the frame tree stage 6 leaves (a sibling ship's frame crossing clears a support restore would refuse; §4.1); Phase A's move cut at its first position-bound crossing and the rest swept along the bound, the step-up's advance bounded before its settle (§9.2); the exact pack normal for the support plane and the crossing test, as for walkability (i35); the stance re-probe's support kept when it is among the passing candidates (§4.7); pair allowances classified once per solve, the dense fan's work counted (§4.5); cross-section admission before a prepared start; the in-memory `Walk` through the ABI's shape check; the contact gate's resting witness requiring a surface under the lowest gear point; §9.3's walking witnesses in the cross-target gate (a 45° ramp, a jump from a rising carriage, the frame switch both ways on a rolled ship, and the 10-minute C2 walk with a state hash every 600 ticks, `check_determinism.ps1 -WalkC2`); `scenario-verify`'s camera defaulted as `FUCScenario::Parse` defaults it; F8-21's entry rounding the final coordinate. **Left (finding 6, for the brief)**: step 2's "most violated face outside `W`" with step 3's retain rule cycles: on walls `x ≥ 0`, `y ≥ 0` and demand `(−12, −8, Z)` units the unchanged demand stays the first candidate (within `E`) with an empty active set, so each round keeps nothing of `W`, the other wall joins, and the 32 rounds end at the zero response (`Z` lost); the code as written (the most violated face, then the other candidates and the fallback when it is already in `W`) returns `(0, 3, Z)`. Selecting outside `W` needs the retain rule or the candidates' tolerance restated first. **i37 Astra r5 of PR #107** (the confirmation round; each with its test first, failing before): **the position bound as a box** (findings 1–3; the coordinator's structural cut, checked first against §9.2, which keeps its count, and against the corpus, unchanged): the ±2²² mm bound is six fixed faces of the feet in every contact set (§4.4 item 4), met at `t = s ÷ o`, touching within `2 δ_h` with allowance `s`, so every sweep responds to it as to a wall — the support's transport stops at it (before, a transport across `+B` followed by a 1 mm move inward was cut at `−B` and swept about 8.4 km), a wall met first keeps its whole slide (`(750, 750)` mm, before `(500, 500)`), and a step-up whose rise it stops is an obstructed step resuming the slide (before, the advance was kept over the tread); round 4's cut and the clamps after the motor are gone, a debug assertion holds the feet in the box, a tick whose sweep met it counts one carry refusal, and a walker stops 1 mm short of it (F8-9's backoff); a bound face is never a support, a step, an exit obstruction or penetrated (§4.3 step 3, §9.2). **Step 2 and repeats** (finding 4; the coordinator's decision on i36): the joining face is the most violated **outside `W`**, and a working set already formed in the solve is not formed again — the round goes on to step 3 with `W` as it is; Astra's walls `∝ (3, 4, 0)` and `(−299, −400, 0)` with `d = (−200, −44, Z)` return `(0, 0, Z)` (before, zero), and the orthogonal case stops at the repeat of `{x}` and keeps `(0, 3, Z)` (§4.5 step 2). **Pair classification** (finding 5): each normal cell holds its distinct normals with their nearest face, a contact scanning only those nearer than itself up to its first partner, classified once per frozen contact set and shared by the displacement and velocity solves; 512 walls along `+X` and 512 along `−X` cost at most 1,024 comparisons (before 524,288), within the 436,096 budget, and the allowances equal the brute-force rule on random clustered sets (§4.5 "Work"). **Prepared starts** (finding 6): `scenario-start` admits every input section (vehicle and actor packs) before extracting, so a shared owner id is refused (§8). **Astra r6** (each with its test first): the sweep classifies opposing pairs over the same contact set as the solver, the touching bound faces included with `δ = 0`, and a swept bound hit keeps `δ = 0` (a 360.4 mm capsule at `+2²²` mm touching a wall 360 mm to its −X side slides the metre it demands; before, every iteration repeated at the same feet); a step-up whose rise or advance the bound stops is no step, the slide resuming from the backed-off riser hit (§4.3 step 3); `scenario-start` merges its two inputs (`Bundle::merge`) before admission, so a section duplicated across them is refused. **Follow-up (r6 finding 3, not in PR 2)**: the classification needs a bounded exact lookup with its construction charged; adversarial near-antiparallel fans exceed §4.5's budget (2,048 normals tilted about 0.11 and 0.95 µrad from `±X`, every pair missing the 10⁻⁶ threshold: 1,048,576 checks against 870,272, and the cells' linear deduplication uncounted). Work, not outcome: no real mesh produces such normals, and the 32-round cap still ends the solve. |


