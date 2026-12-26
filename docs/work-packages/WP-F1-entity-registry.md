# WP-F1 — Entity registry and session ABI v3

Phase 1, wave 1 (`docs/work-packages/WP-F0-phase1-plan.md`). The rules fixture holds two bodies on one axis
(`uc-rules/src/lib.rs`: `BODIES`, `x_mm`, `vx_mm_s`), and the session ABI is one-dimensional (`ucsim/src/records.rs`:
`UcThrust.delta_vx_mm_s`, `UcEntityView.x_mm`). F1 replaces them with:
- a registry of entities keyed by persistent id, with generations and tombstones;
- a frame tree with exact frame changes;
- three-dimensional positions and velocities;
- a rules dispatch skeleton that F4–F8 fill;
- session ABI v3 with an extension rule, so F3–F9 add records without another major;
- an authoritative create command.

**One PR.** The Rust (`uc-core`, `uc-rules`, `ucsim`, `uc-conformance`, `uc-bot`) and the game's C++ port change
together, because the committed header (`game/Source/ThirdParty/UcSimLib/include/ucsim.h`), the staged library and the
game must agree.

**Scope change from the F0 row.** F1 delivers the authoritative create command, its receipt contract and the
recovery queries (§3). Giving the game's ships an identity needs the scenario's pack in the game's session, which F9
loads (F10 writes it). That work moves to **F9**, with the requirements and tests of §6 added to F9's exit check.
F0's F1 and F9 rows change in this PR.

Design review before implementation (Terra): `out/review/f1-brief-terra.md` (11 findings) and
`out/review/f1-brief-terra2.md` (9 findings), answered below.

## 1. Canonical state (`uc-rules`)

**Entities.** Each entity has:
- a persistent id (`PersistId`, `u64`, never 0) and a generation (`u32`, from 1);
- a kind: `Ship` or `Body`. `Body` is a point entity for walkers and props until F8 gives walkers a capsule
  (*amended by WP-F8 PR 2:* a third kind, `Walker`; "Amendments from WP-F8 PR 2" below);
- for a `Ship`, its content: the **zero-based** ordinal of its `vehicle` section among the bundle's vehicle sections,
  in bundle order ("Content" below);
- its frame and a membership epoch (`u64`, from 1);
- its exact position: one `i128` per axis in sixtieths of a millimetre (below);
- its velocity (`i64` mm/s per axis);
- for a ship:
  - its own frame;
  - its test seat holder, `(id, generation)` or vacant;
  - the flight model's state slot (`WP-F0` "Flight-model seam"; F4's): a tag and bytes, empty in F1.

Orientation and angular velocity are not canonical state in F1. F4 defines their quanta (§4 register) and adds them.
ABI v3 reserves their fields (§3), so F4 changes the state hash but not the ABI major.

**Exact position.**
- An axis is the integer `s`, in sixtieths of a millimetre. A tick moves it by the velocity in mm/s exactly:
  v mm/s × 1/60 s = v sixtieths.
- The published millimetre is `floor(s / 60)` (Euclidean), and `s mod 60` is published beside it. The representation
  is unique, so equal positions hash equally. It replaces today's signed truncation and signed remainder, whose pairs
  are not unique.
- **Range.** `s` is kept within `[i64::MIN × 60, i64::MAX × 60 + 59]`, so the published millimetre fits `i64`.
  - The integrator saturates `s` at that range; velocity saturates at `i64`.
  - Saturation is canonical: the same inputs saturate the same way on every target.
  - All intermediate arithmetic is checked `i128`.

**Frames.**
- The root frame is 0 and is its own parent.
- A **ship frame** is created with its ship and removed with it. The ship's exact position places the frame in the
  ship's frame (its parent), so the frame moves with the ship.
- A **content frame** (stations, bodies, landing areas) comes from F3's world section, with a fixed translation in its
  parent. F1 has no such content; it implements the kind and tests it with frames given to a test content view.
- A frame has:
  - an id (`u32`);
  - a parent;
  - an epoch (`u64`, from 1, advancing by one when its parent changes);
  - a kind: `Root`, `Content` or `Ship`, with its owner.
- **Membership.** Every entity is a member of exactly one frame. A ship is a member of its parent frame, never of its
  own. The membership epoch advances by one on every frame change.

**Limits** (§4 register). Each is enforced by a deterministic denial or refusal. Each bounds memory, decoding and
arithmetic.

| Limit | Value | At the limit |
|---|---:|---|
| Live entities | 65,536 | `Create` denied |
| Frame depth below the root | 16 | a create or reframe that would put any frame of the moved subtree deeper is denied |
| Identity slots: distinct ids ever created, session lifetime | 1,048,576 | a `Create` of an id never created before is denied |
| Lanes, session lifetime | 1,048,576 | a command on a new lane is refused at admission (`UC_FULL`) |
| Content frames | 65,536 | the content is refused at session creation |

- **Identity slots.** An id takes a slot at its first create and keeps it for the session, live or tombstoned.
  - Destroy and re-create move the same slot between live and tombstoned, so neither is ever denied for this limit.
    A failed placement can always be cleaned up.
  - Tombstones are never evicted, so ids are never reused.
- **Frames.** At most 131,073 exist: the root, 65,536 content frames and one per live ship.
- **Checkpoint ceiling.** A checkpoint's byte ceiling is computed from the encoded row maxima of every part (§4), the
  lane limit and the queue capacity. It is a published constant, and a restore checks it before decoding.

**Registry operations.** Every operation is a command with a terminal receipt.
- **`Create`** takes a kind, content (ships), frame, position (mm) and velocity. The id is requested or minted.
  - **One id space.** Requested ids are any non-zero `u64`. This includes the game's existing full-width hashed
    identities (`SCGrants::FleetShipId`).
  - **Minted ids.**
    - They come from a mint cursor in canonical state, starting at 1.
    - The mint takes the cursor's value if it is neither live nor tombstoned, else the next such value. The skip is
      bounded by the live and tombstone limits.
    - The cursor then moves past the minted value. Requested ids do not move it.
  - **A requested id** is denied while it is live. A tombstoned id is re-created with its generation plus one.
  - **Exhaustion.** The mint cursor, the frame allocator, generations and epochs are checked. When one would overflow,
    the operation is denied. Nothing wraps, so a stale reference never revives.
  - **Atomicity.** A create checks every precondition (content, frame, depth, range, id, counters, limits) before it
    allocates anything. A denied create changes nothing.
  - **Receipt.** It carries the id and the generation (§3).
- **`Destroy`.**
  - It removes the entity and records a tombstone (id, last generation).
  - Destroying a ship removes its frame. A ship whose frame still has members is denied; they must leave first.
  - Destroying an entity vacates every test seat it holds, in the same command, in ship id order.
  - Tombstones live for the session. Phase 2's `persistd` owns identity lifetime.
- **`Reframe`.** See "Exact frame changes" below.

Phase 2's `persistd` mints cluster ids instead. The command shape stays.

**Exact frame changes (`Reframe`).**
- **When.** A reframe takes effect at its position in the tick's command log (§2). It reads the tree, the positions
  and the velocities as the earlier commands of the tick left them, before this tick's integration. A ship created
  earlier in the same tick is therefore a valid target, and a parent reframed earlier in the tick is seen in its new
  place.
- **Position.**
  1. The entity's position is carried to the root by adding each ancestor frame's translation in sixtieths. A ship
     frame's translation is its ship's `s`; a content frame's is its translation × 60.
  2. It is then brought down into the new frame by subtracting that frame's chain the same way.

  Checked `i128` throughout; the depth limit keeps every sum far inside `i128`.
- **Velocity.** The velocity is changed by the same chains of ship-frame velocities. Content frames do not move in F1.
- **The moved subtree.** Reframing a ship moves its own frame and everything in it. The members' positions are
  relative to that frame, so they keep their world pose without being touched. The depth check covers the whole moved
  subtree.
- **Several reframes in one tick** apply in log order, each to the state the previous one left. A child reframed after
  its parent uses the parent's new place, so world poses are preserved at every step.
- **Denied.** A reframe is denied, and nothing changes, if:
  - its result does not fit the position range or `i64` velocity;
  - it would make a frame its own ancestor (a ship into its own frame or a descendant);
  - it would break the depth limit.
- **Rotation.** While orientation is not canonical (until F4), every frame's rotation is the identity. F4 adds rotation
  to the transform, in this stage.

**The test seat.**
- `Claim` and `Release` stay as the fixture's arbitration: a body claims a ship's test seat, the first claim wins, the
  holder releases. Receipts keep their coverage.
- The holder is fenced by incarnation: `(id, generation)`.
  - A release by another incarnation of the same id is denied.
  - Destroying the holder vacates the seat (above).
- The real seat authority is the registrar (WP-N5), which F1 does not change.

**Content.**
- A ship's content names an **asset**: its vehicle section's id. Its companions are the sections of the ruleset's
  other required kinds **with the same id**.
- The ruleset declares, per entity kind, the `(kind, schema)` pairs required:
  - in F1 a ship requires `vehicle` schema 1 only;
  - F4 adds `flight` schema 1, whose section also carries the reference model's quantum data (WP-F5 PR 2: schema 2);
  - *amended by WP-F6 PR 1:* F6 adds the pair `(quantum, 1)`, the ruleset's own, required of every ship beside the
    flight model's pairs (`Requirements::of`; `WP-F0` "Flight-model seam", pack data).
- **At session creation** every asset in the bundle is checked:
  - each vehicle section has every required companion, at the required schema;
  - no companion section lacks its vehicle section (no orphan `flight` or `quantum` with another asset's id);
  - the sections the ruleset requires of every session are present: none in F1; F3's world will be one.

  A failure is `UC_INCOMPATIBLE` before any session exists.
- **At `Create`** the ordinal must name a vehicle section (0 to n − 1), else the create is denied. Session creation has
  already checked its companions.
- The ordinal is stable because the bundle digest pins the order. A reordered bundle is different content with a
  different digest.
- **Toy content.** The toy session's content becomes a synthetic bundle: the `uc-pack` fixtures' vehicle and platform
  frames (`crates/uc-pack/fixtures/`), assembled by `ucsim`. `uc_create` without a pack uses it, and its digest is the
  toy pack digest. Every session starts with an empty registry (the root frame and its content frames); scenarios and
  corpus cases create their entities.

**Dispatch skeleton.**
- `uc-rules` gets the modules `flight/`, `environment`, `quantum`, `landing` and `walk`, each empty.
- One dispatch runs the tick (§2). In F1 every stage but commands and integration is a no-op. F4–F8 fill their stage
  without reordering.
- `uc-rules/build.rs` seals the sources into the rules digest. It now walks module directories too: it read only the
  top level of `src` before.

**Content view.** The rules read content through a read-only view of the session's bundle. This is a change to
`uc-core`'s `Ruleset` contract: an associated content type, passed by reference. The Orrery origin header stays, and
the change is noted in it.

## 2. A tick, and admission versus execution

**Admission** (`uc_submit`, any time before the target tick seals) checks only what cannot change before execution:
- record size and version;
- a known kind;
- a well-formed payload, with reserved bytes zero (§3);
- non-zero, increasing `source_seq` and `request_id` on the command's lane;
- the lane limit;
- `target_tick` after the sealed tick;
- queue capacity.

The codes are the existing ones: `ACCEPTED`, `DUPLICATE`, `LATE`, `FULL`, `BAD_COMMAND`.

**Execution** (at the sealed tick). Every accepted command gets exactly one terminal receipt.
- Preconditions are checked when the command executes, against the state the commands before it left, never at
  admission:
  - the target is live;
  - its generation, membership epoch and frame are current;
  - content, range, depth and limits.
- A failed precondition is terminal:
  - `STALE`: the target's generation, membership epoch or frame is no longer the command's;
  - `DENIED`: the target was never created, a requested id is live, a cycle, range, depth, a limit, exhaustion, a seat.
- A command accepted for a later tick therefore sees a destroy, a re-create or a reframe that happened in between.

**Tick order.**
1. **Commands**, in log order: admission order, which the authority fixes (VC-2). Each command is applied completely,
   against the state the previous one left, before the next:
   - registry operations, reframes, thrust, claims and releases;
   - so `Thrust; Reframe` and `Reframe; Thrust` mean what they say;
   - a command for an entity created earlier in the same tick under a requested id executes against it;
   - a minted id is learned from the receipt, so it is addressed in a later tick.
2. Environment sample (F5).
3. Model step (F4).
4. **Integration**: each entity's exact position moves by its velocity.
5. Contact (F4, F7).
6. Frame transitions generated by rules (F7, F8). They follow the same exact rule as `Reframe`.

Stages 2–6 run per entity in persistent-id order through `uc-core`'s executor, as today. Cross-entity effects of
stages 2–6 travel as events consumed at the next tick (the existing contract). Stage 1 is world-level: it changes the
set of entities and the frame tree. Per-entity witnessing (Phase 3) will need stage 1's touched set; it is out of scope
here.

**No thrust supersession.**
- Today a lane's earlier thrusts in a tick are superseded by its last, decided before execution. That cannot be made
  consistent with precondition checks at execution: a later stale sample would discard an earlier valid one.
- In v3 a thrust is a velocity increment, and every one executes in log order under its own preconditions.
- F4's pilot demand is a latched state: each demand command sets it, so the last applicable one wins by log order
  alone.
- `UC_SUPERSEDED` stays defined but unused in F1.

**Lanes.** The duplicate lane is the header's `entity`:
- the subject of `Thrust`, `Reframe`, `Destroy`, `Claim` and `Release`;
- the requested id of a `Create`, or 0 for minted creates.

Lane 0 takes any number of concurrent minted creates under increasing sequence numbers. Lanes are kept in a map; the
array of two goes. A receipt is correlated by `(lane, request_id)`.

## 3. Session ABI v3 (`ucsim`)

**Version.**
- `UC_ABI_VERSION` is 3. `uc_get_api` accepts major 3 only; a v2 client gets `UC_INCOMPATIBLE` before any session
  exists.
- A record whose version is not 3 is refused: `UC_BAD_COMMAND` for a command, `UC_INVALID` otherwise.
- The registrar records (`UcGrant*`, `UcSeatSpec`) keep their layout at version 3. Their arbitration corpus and the
  game's grant tests are rerun (exit check).

**Layouts.** Little-endian, 8-byte aligned. Offsets are checked by Rust `offset_of` tests and C++ `static_assert`s.
`UcCommandHeader` is unchanged (80 bytes): `size`, `version`, `kind`, `frame`, `entity`, `generation`, `frame_epoch`,
`authority_epoch`, `source_seq`, `request_id`, `target_tick`, `sample_ns`. Then:

| Record | Size | Fields: name `C type` (offset) |
|---|---:|---|
| `UcCommand` | 176 | `header` (0), `payload` union of 96 bytes (80) |
| `UcReceipt` | 56 | `size` `uint32_t` (0), `version` `uint32_t` (4), `code` `uint32_t` (8), reserved `uint32_t` (12), `lane` `uint64_t` (16), `request_id` `uint64_t` (24), `tick` `uint64_t` (32), `generation` `uint64_t` (40), `result` `uint64_t` (48) |
| `UcEntityView` | 192 | `size` `uint32_t` (0), `version` `uint32_t` (4), `kind` `uint32_t` (8), `frame` `uint32_t` (12), `entity` `uint64_t` (16), `generation` `uint64_t` (24), `membership_epoch` `uint64_t` (32), `authority_epoch` `uint64_t` (40), `content` `uint32_t` (48), reserved `uint32_t` (52), `pos_mm[3]` `int64_t` (56), `sub_mm[3]` `int64_t` (80), `vel_mm_s[3]` `int64_t` (104), reserved `orientation[4]` `int32_t` (128), reserved `angular_velocity[3]` `int64_t` (144), `seat_holder` `uint64_t` (168), `seat_holder_generation` `uint64_t` (176), `sample_tick` `uint64_t` (184) |
| `UcFrame` | 104 | `size` `uint32_t` (0), `version` `uint32_t` (4), `frame` `uint32_t` (8), `parent` `uint32_t` (12), `kind` `uint32_t` (16), reserved `uint32_t` (20), `owner` `uint64_t` (24), `epoch` `uint64_t` (32), `pos_mm[3]` `int64_t` (40), `sub_mm[3]` `int64_t` (64), reserved `orientation[4]` `int32_t` (88) |
| `UcTombstone` | 32 | `size` `uint32_t` (0), `version` `uint32_t` (4), `entity` `uint64_t` (8), `generation` `uint64_t` (16), `tick` `uint64_t` (24) |

**Generations on the wire** are `uint64_t`; canonical generations are `u32`. The library writes the `u32` widened. A
command naming a generation above `u32::MAX` never matches, so it is `STALE`, or `DENIED` for a never-created target.

**Command payloads.** Offsets are within the payload; every byte not listed must be zero.

| Kind | Header `entity` / `generation` / `frame` / `frame_epoch` | Payload |
|---|---|---|
| `UC_THRUST` | subject, its generation, frame, membership epoch | `delta_v_mm_s[3]` `i64` (0) |
| `UC_CREATE` | requested id or 0; 0; 0; 0 | `kind` `uint32_t` (0), `frame` `uint32_t` (4), `content` `uint32_t` (8), reserved `uint32_t` (12), `pos_mm[3]` `int64_t` (16), `vel_mm_s[3]` `int64_t` (40) |
| `UC_DESTROY` | subject, generation, frame, membership epoch | none |
| `UC_REFRAME` | subject, generation, frame, membership epoch | `frame` `u32` (0), reserved `u32` (4) |
| `UC_CLAIM`, `UC_RELEASE` | claimant, generation, frame, membership epoch | `ship` `u64` (0), `ship_generation` `u64` (8) |

- `authority_epoch` must be 1: one local authority in Phase 1, as today.
- An unknown kind or a non-zero unlisted byte is `UC_BAD_COMMAND`.
- **Later command kinds** (F4's pilot demand, F6's quantum orders) must fit the 96-byte payload and are announced by a
  capability bit. A kind that needs more is a new major.

**Receipts.**
- For a create: `result` is the id and `generation` its generation.
- Otherwise: the subject's generation at execution and `result` zero; for a `DENIED` of a never-created target,
  `generation` is zero.
- Codes: `APPLIED`, `GRANTED`, `DENIED`, `RELEASED`, `STALE` and `CANCELLED`. No new code.

**Publications.**
- Entity and frame arrays are variable, in id order, sized by the caller's buffers under the existing `UC_TOO_SMALL`
  contract. An empty registry publishes zero entities and the root frame (plus content frames).
- Tombstones are a transition array: the entities destroyed in the publication's tick (below).

**The extension rule.**
- **Published sizes.** Each record that may grow has its sizes published in the header as constants
  (`UC_BUFFERS_SIZE_V3_0`, `UC_BUFFERS_SIZE_V3_1`, …). In F1:
  - `UcBuffers` v3.0 (72 bytes) has the four arrays with capacities and strides; v3.1 (88 bytes) appends the tombstone
    triple.
  - `UcPublication` v3.0 (112 bytes) ends with the four counts; v3.1 (120 bytes) appends `tombstone_count` and a
    reserved `u32`.
  - `UcStatus`, `UcSchedule`, `UcAdmission`, `UcConfig`, `UcCursor` and the grant records are v3.0 only, for now.
- **Inputs** (`UcConfig`, `UcBuffers`, `UcCursor`, the grant command):
  - `size` must be one of the record's published sizes, or larger than the largest with every extra byte zero;
    anything else is `UC_INVALID`;
  - fields beyond the caller's size are taken as absent (zero).
- **Outputs** (`UcPublication`, `UcStatus`, `UcSchedule`, `UcGrantView`, `UcGrantAdmission`):
  - the caller sets `size` to at least the record's v3.0 size before the call;
  - the library writes the **largest published prefix** that fits the caller's size (complete fields only), zero-fills
    the rest of the caller's size, and sets `size` to that prefix's length;
  - it never writes past the caller's size.
- **Publication arrays.**
  - `UcBuffers` gives each array an aligned base and a stride in bytes. The stride is a multiple of 8 and at least the
    element's v3.0 size, else `UC_INVALID`.
  - Each element is written like an output record: the largest published prefix that fits the stride, then zeros to
    the stride. Its own `size` field reports the prefix.
- **Frozen in v3.** Records embedded in another keep their v3.0 footprint for the whole major, because growing them
  would move their container's fields: `UcCursor` inside `UcPublication`, and `UcConfig` (the API table's
  `toy_config`, before the function slots). The API table itself grows only by appending slots, as today.
- **Optional arrays.** Coverage is judged by the **selected published prefix** of each record, not by its raw size.
  For example, a 116-byte `UcPublication` selects the 112-byte v3.0 prefix, which does not cover `tombstone_count`.
  - An optional array is used only when the selected prefix of the caller's `UcBuffers` covers its triple **and** the
    selected prefix of the caller's `UcPublication` covers its count.
  - Exactly one of the two covered is `UC_INVALID`.
  - Neither covered means the array is absent, with no error.
- **`UC_TOO_SMALL`.** The library writes only the publication header (within the caller's size) with the required
  counts. It writes no array element and does not advance the cursor, as today.
- **Plain input and output arrays** (the commands, admissions, seat specifications, corpus commands and corpus ticks)
  have a fixed element layout for the whole major. Growing one is a new major. Only the publication arrays carry
  strides.
- **First extension.** It is in F1, so the rule is tested with a real array: tombstones, under capability bit
  `UC_CAP_TOMBSTONES` (v3.1 of `UcBuffers` and `UcPublication`).
- **Tests.**
  - **An old caller:** v3.0 `UcBuffers` and `UcPublication`, compiled as their own Rust structs, with at least two
    elements in every array. It sees no tombstones, the returned `size` fields are checked, and guard bytes after each
    output are untouched.
  - **A 116-byte `UcPublication`** with a v3.1 `UcBuffers` is refused: the selected prefix is v3.0.
  - **A new caller:** v3.1. It gets tombstones, with at least two elements in every array, larger strides and guard
    bytes. The returned `size` fields are checked.
  - **A misaligned stride** (for example 193 for `UcEntityView`) is refused.
  - **A batch of two commands** in one `uc_submit`, with guard bytes after the admissions.
  - **A caller newer than the library:** larger records, emulated through the library's internal size parameter.
    Zero tails are accepted; a non-zero tail is refused.
  - **Mixed coverage:** a v3.1 `UcBuffers` with a v3.0 `UcPublication` is refused.
  - **Commands:** a non-zero unlisted payload byte is refused.

**Resync and recovery.**
- **`UC_RESYNC` delivers a full baseline.** The client replaces its whole entity and frame view with it and retires
  every identity the baseline lacks, whatever transitions it missed. Tombstones only speed up retirement between
  consecutive publications.
- **Missed receipts.** Receipts not read before a resync are not repeated.
  - `uc_lane_receipt(session, lane, out)` returns the lane's latest terminal receipt, kept with the lane's duplicate
    marks and checkpointed with them.
  - With one outstanding request per lane, a client can always recover the outcome.
  - Creates the client must reconcile use a **requested id**, with one outstanding request per lane. After a lost
    receipt, the lane receipt gives the outcome, and a baseline shows whether that incarnation is still live. The
    baseline alone is not proof: a create denied for a live id leaves the id visible too.
  - Minted creates are for entities whose creator does not need to reconcile them (the debug bodies). Lane 0's latest
    receipt is still kept.
- **Tests.** A destruction and a create receipt, each lost across history rollover and across a restore, are
  recovered from the baseline and from the lane receipt.

**Checkpoint v3.** Every field that affects continuation.
- **Identity, checked on restore:**
  - the magic `UCN1CP03`;
  - the rules version and digest;
  - the pack digest;
  - the universe seed, which keys every tick's RNG.
- **State:**
  - the tick and the event watermark;
  - the registry encoding (§4);
  - for each lane, in lane order: its duplicate marks and its latest terminal receipt, if it has one;
  - the pending commands as admitted, in admission order.
- **The publication history is not checkpointed.** A restore starts a new history revision, as today, so a reader's
  cursor resyncs with a full baseline.
- **Decoding is bounded and atomic.** The byte length and every count are checked against the limits before any
  allocation. The decoded state is validated before anything is installed:
  - **Frames.** Frame 0 is the root and is its own parent. That edge is the only exemption: every other frame's parent
    chain reaches 0 within the depth limit, without a cycle. Every ship frame has its live ship. Frame ids lie below
    the frame allocator, which lies above the content frames.
  - **Entities.** Every member is in a live frame. Every test-seat holder is a live `Body` of the recorded generation,
    or vacant; a checkpoint naming a `Ship` is refused. Epochs and generations are at least 1.
  - **Ids.** Tombstones are disjoint from live ids, and together they are the identity slots, within their limit. The
    mint cursor is at least 1. Requested ids may lie anywhere, above or below the cursor.
  - **Lanes.**
    - A lane's latest terminal receipt is optional: a lane whose only commands are still pending has none.
    - When present, the receipt's lane is the lane, its request id is at most the lane's mark, and its tick is at
      most the restored tick.
  - **Pending commands.** Each is checked structurally: target tick after the restored tick, queue limit. They are then
    admitted in their saved order against fresh temporary marks, and the resulting marks must not exceed the saved
    ones. Entity preconditions are not applied, since those belong to execution.

  A failure leaves the session as it was.
- A v2 checkpoint is refused (`UC_INCOMPATIBLE`), as are a mismatched seed, rules or content.
- **Tests.**
  - A high requested id with the mint cursor at 1.
  - Several pending commands on one lane, and a restore before a new lane's first execution (no receipt yet).
  - Each limit's boundary, including identity slots through destroy, re-create and restore.
  - Malformed graphs (a cycle away from the root), a `Ship` as a seat holder, receipts beyond their marks.

**Header.** It is generated as today (`crates/ucsim/include/ucsim.h`) and staged into
`game/Source/ThirdParty/UcSimLib/include/` by `game/scripts/build_ucsim.ps1`.

## 4. Canonical encoding and the state hash

The state hash is BLAKE3 over a documented, length-delimited, little-endian encoding of the registry. It is specified
in `docs/04-persistent-universe.md` §3, beside the session contract, with golden bytes in a test. The parts, in order:
1. the encoding version (`u32`);
2. the counters: the mint cursor and the frame allocator;
3. tombstones: a count, then `(id, generation)` in id order;
4. frames: a count, then each frame in id order: id, parent, kind, owner, epoch, translation `i128` × 3;
5. entities: a count, then each entity in id order:
   - id, generation, kind, content, frame, membership epoch;
   - `s` as `i128` × 3, velocity `i64` × 3;
   - for a ship: its frame, the seat holder `(id, generation)`, and the model-state tag, length and bytes.

Diagnostics print each part's own hash, so a differing witness names the part that differs.

## 5. Corpus and conformance

**Replay goes through the live path.** Today's runner preflights the log without stepping and admits each command
just before its tick. It cannot express early admission, pending commands or refused admissions. In v3:
- A corpus command carries `admit_after` (the sealed tick after which it is submitted) and `target_tick`.
- Each case lists expected admission codes, including refusals. A refused admission is a witness, not an abort.
- The runner submits each tick's commands through `admit`, in file order, then steps. It is the same path that
  `uc_submit` and the live scheduler use.
- The preflight keeps only file-level checks: `admit_after` must not decrease.
- `UcCorpusTick` gains an admission hash, beside the state and receipt hashes.
- `uc_run_corpus` takes `UcCorpusCommand { admit_after, command }`.
- **Control.** A test submits the same commands through `uc_submit` and `uc_step` on an offline session and gets the
  corpus's rows.

**Authoring (as built).** The cases are scripts in Rust (`crates/uc-conformance/src/scripts.rs`), which name entities by
id and frames by their ship. A resolver drives a toy session through the ABI and fills in each command's fence, frame
and sequence numbers from the latest publication, as a client would.
- The result is one explicit log, `corpus/log.json`. Its `u64` values are decimal strings.
- Every runner replays that log: `uc-conformance`, `uc-bot` (both targets) and the game's corpus runner.
- A test keeps `log.json`, `perturbed.json` and `expected.json` equal to what the scripts and the rules produce.
  `UC_REBASELINE=1` rewrites them for review.
- `cases.json` is gone.

**Cases** (actions `create`, `destroy`, `reframe`, `thrust` (three axes), `claim`, `release`):
- **Many entities.** At least 64 ships and bodies, created and destroyed over the run. Ids are re-requested after
  destruction (generation advance), and concurrent minted creates run on lane 0. A churn case passes the live-entity
  limit in total creations.
- **Frames.**
  - A body boards a moving ship, rides it and leaves it. Positive and negative fractional offsets are checked against
    hand-computed exact values.
  - A nested ship: a ship in a ship's frame, with a body in the inner ship.
  - Both crossing directions, in the tick the parent moves.
  - In one tick: a parent created then entered; a parent reframed and then its child; two reframes of one entity.
  - A reframe into the ship's own descendant is denied; so is a depth violation by the moved subtree.
  - Positions near the range limits: saturated, or the reframe denied.
- **Ordering.**
  - `Thrust; Reframe` and `Reframe; Thrust` in one tick.
  - A command admitted for a later tick across a destroy, a re-create and a reframe of its subject (`STALE`).
  - A valid thrust followed, in the same tick, by a stale one: the first applies.
  - A same-tick requested-id create, then a command on it.
- **Admission.** Duplicate, late, full, a new lane at the lane limit, and malformed commands are refused. Stale and
  unknown targets get terminal receipts.
- **Identity.** A collision of a requested id with a live minted id.
- **Not in the corpus (as built).** These run as `uc-rules` tests over crafted registries (`crates/uc-rules/tests/world.rs`),
  because the corpus starts from an empty session and a log of 65,536 creations would dwarf it:
  - exhaustion at each limit;
  - a denied create consuming nothing;
  - churn past the live limit;
  - identity slots through destroy, re-create and restore;
  - the depth limit.

  The lane limit is a `ucsim` unit test of admission.
- **Test seat.** A claim, the holder destroyed and re-created, then a delayed release by the old incarnation: `STALE`
  (its claimant generation no longer matches).
- **Checkpoint and restore** in the middle of each case. Pending commands and a non-zero seed are included. Hashes,
  admissions, receipts, events, the watermark and lane receipts are compared with the uninterrupted run.

**Witnesses.**
- `expected.json` and `perturbed.json` are re-baselined. Per WP-N2, the change is reviewed with the rule change: the
  PR lists each case's first differing tick and why.
- The perturbed comparator runs on both targets.
- `uc-bot` and `uc-conformance` read the new corpus.
- The arbitration corpus (registrar) is rerun unchanged.
- `scripts/check_determinism.ps1`: Windows equals Arch on every line.

## 6. Game (C++)

**In this PR: a port with no new behaviour.**
- `UCSimSession` and `UCSimSubsystem` read variable, id-ordered entity and frame arrays at v3.1 sizes. The checks for
  exactly two ordered bodies (`UCSimSubsystem.cpp`) become checks of id order, sample tick and count limits.
- On resync the view is replaced whole.
- The toy session's debug content (as built): at session open the subsystem creates bodies 1 and 2 (moving at +60 and
  −60 mm/s along X, as the old fixture's bodies did) and ship 3, whose test seat the bodies claim, under requested ids
  (`UCSim::ToyContent`). The claims and releases of the old toy keep their outcomes. The debug actor draws bodies 1 and
  2.
- The corpus runner (`UCSimCorpus.cpp`) feeds v3 corpus commands.
- RPC routes carry ids as decimal strings, both ways (`UCSimRpc.cpp`): JSON numbers lose `u64` ids above 2⁵³. A test
  round-trips an id with the high bit set.
- `UCSimTests`, `UCGrantTests`, `UCGrantPIETests` and `UCContactGateTests` build and pass. The RPC corpus run gives
  the corpus witnesses.

**Moved to F9** (added to F9's row and exit check; F9 loads the scenario bundle that F10 writes):
- **Content.** Load the scenario's bundle into the game's session and resolve a placed ship's class to its vehicle
  ordinal. A class without one stays local, as today.
- **Identity by requested id.**
  - A placed ship (prepared, Garage or ad hoc) is created under a requested id: its existing full-width identity, or a
    fresh one the game draws.
  - The placement is usable only after the terminal receipt. `APPLIED` gives the generation, and the placement is
    stamped with `(id, generation)` (a new stamping path; `StampPlacementShipId` consumes an existing identity).
- **Recovery.**
  - **Amended by WP-F9 PR 1 (§3.2):** a request's lane is its header's entity; an **exclusive** identity request
    (`UC_CREATE`, `UC_DESTROY`; `UC_PAD_SPAWN` from F9 Part B) is the last admitted command on its lane, targeted after
    every earlier one, and alone on the lane from its admission attempt until its terminal is matched; orders (an
    action-bearing walk included) are reconciled from state; input samples are latched; toy and test commands are
    ordered and never coalesced. The game's only submission path is its lane queue (`FUCLaneQueue`). The guarantee this
    section needs — the create's and destroy's outcomes are always recoverable exactly — is kept. The identity items
    are done for RPC-created ships (`/sim/ship/create`, `/sim/ship/destroy`; WP-F9 §3.6); prepared, Garage and pad
    ships follow in F9 PR 2.
  - A placement is stamped, or cleaned up, only after its `(lane, request_id)` is matched to an `APPLIED` receipt.
    The receipt comes from the publication or, if it was lost, from `uc_lane_receipt`. A baseline then confirms that
    the returned incarnation `(id, generation)` is still live.
  - The baseline alone is never taken as success: a create denied because its requested id was already live leaves
    that id visible too.
  - A failed placement destroys the created entity.
  - Teardown destroys it after its members leave. A denied destroy is retried after they do.
  - No create is left live and unknown to the game.
- **Registrar fencing.** The registrar has no generation, and the game derives seat, door and lift keys from the ship
  id. Resources therefore key on the incarnation `(id, generation)`, so a re-created ship never inherits the grants or
  door state of the destroyed one. A destroy releases the ship's grants first.
- **F9's exit tests:**
  - a real-pack Golem placed with an identity, with its seat claim through the registrar;
  - a failed placement;
  - a denied destroy and its retry;
  - a lost receipt, both an `APPLIED` and a `DENIED` for a requested id that was already live;
  - re-creation while a seat and a door are held, with delayed old-incarnation operations.

## Amendments from WP-F6 PR 2

- **Receipts** (WP-F6 §8.1): a `DENIED` `UC_QUANTUM` receipt whose subject is a live ship and whose order fails a
  quantum check carries `result = (21 << 32) | code`, code 1–21; the generic subject outcomes keep this section's
  contract (never created or a body: `DENIED`, result 0; a stale incarnation: `STALE`, result 0). The checkpoint
  validator checks the representation only: besides an applied create's id (whatever its value), a tagged result is
  accepted exactly on a `DENIED` receipt of a non-zero lane with a generation of 1 to `u32::MAX`.
- **Admission:** `UC_QUANTUM`'s header `frame` and `frame_epoch` must be zero, as `UC_PILOT`'s and `UC_DEMAND`'s; a bound
  session admits only its own actor's orders.
- **The event watermark:** a tick publishes at most `UC_EVENTS_PER_TICK_MAX` = 196,992 events (every command, the
  quantum orders' extra events, stage 3q and stage 6 per ship, the registrar's transitions); checkpoint v6 (`UCN1CP06`)
  accepts any watermark up to `tick × UC_EVENTS_PER_TICK_MAX`.
- **The counter exhaustion policy** (declared, owner-directed): every entry point that advances a session (`uc_step(n)`,
  the live worker's tick under the host lock before anything it writes, `uc_run_corpus` before its first admission)
  checks for the whole call, in `u128`, that `tick + n`, `watermark + n × UC_EVENTS_PER_TICK_MAX`, `serial + n` (one
  publication in reserve for `uc_stop`) and a bound session's `origin + tick + n` stay within `u64`; a failure is
  `UC_INVALID` with nothing changed and makes the session terminal through the existing path. `Host::publish`'s
  serial and watermark are checked returns; the registrar's pilot transitions and the scheduler's debt reset form
  `tick + 1` with `checked_add`.
- **`uc_schedule` at the last tick:** `next_tick = 0` and `next_deadline_ns = 0` when the sealed tick is `u64::MAX`.
- **Restore-equal** (WP-F6 §8.2): a restore publishes once at the restored tick under the **receiving** session's
  cursor (its epoch, its revision + 1), with empty transient arrays; the tick, the watermark, the state and part hashes,
  every view and every lane's recoverable receipt are equal at `K`, and every replayed tick's record from `K + 1`.

## Amendments from WP-F8 PR 2

What #107 merged, restated here because this brief holds the entity kinds and the commands (WP-F8 §14). The numbers
are allocated in `docs/pu/allocations.md`; the layouts and rules are WP-F8 §2, §6 and §7.

- **Entity kinds (§1):** a third kind, `Walker` (`UC_KIND_WALKER` = 3). Its content is the ordinal of its `actor`
  section; its part (mode, stance, facing, support, input latch) is WP-F8 §2.2. `Body` stays a point entity.
- **Commands (§3).** After `UC_QUANTUM` (21):

  | Kind | Command | Lane and fences | Payload (offsets in the 96-byte payload) |
  |---:|---|---|---|
  | 22 | `UC_WALK` | the walker; the header's `frame` and `frame_epoch`, the payload's `pose_epoch` | `UcWalk`, 72 bytes: `pose_epoch u64` (0), `move_ppm [i32; 2]` (8), `facing u32` µdeg (16), `gait` (20), `jump_seq` (24), `crouch` (28), `hold_ticks` 1–60 (32), `action` (36: 0 none, 1 mount ladder, 2 place), `action_ref` (40), `action_end` (44), `place_mm [i64; 3]` (48) |
  | 23 | reserved for `UC_SEATING` (WP-F8 Part B) | — | refused at admission with `UC_BAD_COMMAND` |
  | 24 | `UC_DOOR_ORDER` | the ship; header `frame` and `frame_epoch` zero | `UcDoorOrder`, 24 bytes: `actor u64` (0), `aperture u32` (8), `action u32` (12: 1–6), `access u32` (16: reserved, 0), reserved (20) |
  | 25 | `UC_LIFT_CALL` | the ship; header `frame` and `frame_epoch` zero | `UcLiftCall`, 24 bytes: `actor u64` (0), `lift u32` (8), `stop u32` (12), `action u32` (16: 0 call, 1 close), `source u32` (20: the call source + 1, 0 a bare call) |

  A walker command's `DENIED` receipt has result 0: there is no tagged refusal. A mismatched fence (the header's frame or
  frame epoch, a mismatched generation, or a destroyed id) or a `UC_WALK` whose `pose_epoch` is not the walker's is `STALE`;
  an id never created is `DENIED` with result 0, as for every fenced command (`uc-rules/src/world_walk.rs` `walk_op`). `UC_CREATE` creates a walker
  with kind 3 (WP-F8 §7.1).
- **Publication (§3):** read tier 4 ("v3.4"): `UcWalker` (176 bytes; bytes 68–175 reserved for Part B), `UcLiftState`
  (80) and `UcAperture` (48), with `UcBuffers` 184 and `UcPublication` 152, covered together; `UcStatus` grows to 104
  bytes. Announced by `UC_CAP_WALK` = 131,072; `UC_CAP_WALK_GRANTS` = 262,144 is defined and never advertised.
- **Encoding and checkpoint (§4):** registry encoding 5 (the walker row; each ship's sparse aperture and lift rows,
  keyed by ordinal), checkpoint v7 (`UCN1CP07`), `RULES_VERSION` 5. The grammar is `docs/04-persistent-universe.md` §3.
- **The event bound** is unchanged by PR 2 (196,992): F8's caller commands are within the callers' 128.

## Exit check

- `cargo test --locked` on `uc-core`, `uc-rules`, `ucsim`, `uc-conformance` and `uc-bot`, with no warnings. This
  includes:
  - the layout assertions;
  - v2 refusal at `uc_get_api`, for a record and for a checkpoint;
  - the extension tests with guard bytes;
  - the recovery tests;
  - the canonical-encoding golden bytes;
  - the required-section tests: several assets with the first and last ordinals; a missing companion; a companion at
    the wrong schema; an orphan; an ordinal out of range; a reordered bundle under its own digest; a test ruleset
    requiring a kind for every session;
  - publications growing from empty, buffer retries and resync.
- The corpus is re-baselined and reviewed. `scripts/check_determinism.ps1` is equal on both targets, including the
  perturbed comparator.
- The editor build is green. `UnrealCitizen.Sim` and the grant automation pass. The RPC corpus run in the game gives
  the corpus witnesses, and the high-bit id survives the RPC round trip.
- The PIE Lifetime check passes on the new library.
- Step cost is recorded with 1,000 entities, for information: µs per entity-tick, Windows and Arch. F4 owns §2.4's
  3 µs budget.

## Register (§4)

- **Frame and id widths:** adopt, as the F0 plan says (`u32` frames, `u64` persistent ids). New: `u32` generations,
  `u64` epochs, checked, never wrapping.
- **Session limits** (new, F1, provisional): the five limits of §1. They bound memory, checkpoints, publications and
  reframe arithmetic. Re-measured in Phase 3 with the interest mesh; `persistd` replaces session-lifetime tombstones
  in Phase 2.
- **Position representation** (new, F1): sixtieths of a millimetre per axis (the 1 mm lattice at the 60 Hz tick
  without rounding), published as floor millimetres plus the sub-millimetre part.
- **Minted ids:** a cursor from 1 in one id space with requested ids, skipping live and tombstoned ids.
- **The orientation slot** is reserved in the ABI; its quanta are F4's row.
- **Command payload:** 96 bytes; a larger command is a new major.
- No Orrery code or constants are copied. The `Ruleset` and executor changes are to copied code (`uc-core`), noted in
  their headers.

## Not in F1

- Orientation, angular motion and flight (F4).
- Content frames from the world section, and their rotation (F3, F5).
- Walking (F8).
- Loading the scenario bundle into the game's session, and ship identity in the game (F9, §6).
- Network identity minting (Phase 2).
