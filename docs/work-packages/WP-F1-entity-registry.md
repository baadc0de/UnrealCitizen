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

**Scope change from the F0 row.** F1 delivers the authoritative create command and its receipt contract. Giving
`/ship/spawn` ships an identity needs the scenario's pack in the game's session and a vehicle section for the spawned
class. Neither exists yet: loading the bundle is F10's, using it in play is F9's. The game wiring therefore moves to
the first package that loads the bundle into the game's session. Its requirements are in §6. F0's F1 row is updated in
this PR.

Design review before implementation: Terra, `out/review/f1-brief-terra.md` (11 findings, answered below).

## 1. Canonical state (`uc-rules`)

**Entities.** Each entity has:
- a persistent id (`PersistId`, `u64`, never 0) and a generation (`u32`, from 1);
- a kind: `Ship` or `Body`. `Body` is a point entity for walkers and props until F8 gives walkers a capsule;
- for a `Ship`, its content: the ordinal of its `vehicle` section among the bundle's vehicle sections, in bundle order
  (§1, "Content");
- its frame and a membership epoch (`u64`, from 1);
- its exact position: one `i128` per axis in sixtieths of a millimetre (below);
- its velocity (`i64` mm/s per axis);
- the test seat holder (a ship only, below);
- for a ship, the flight model's state slot: tag and length, empty in F1 (`WP-F0` "Flight-model seam"; F4's).

Orientation and angular velocity are not canonical state in F1. F4 defines their quanta (§4 register) and adds them.
ABI v3 reserves their fields (§3), so F4 changes the state hash but not the ABI major.

**Exact position.**
- An axis is the integer `s`, in sixtieths of a millimetre. A tick moves it by the velocity in mm/s exactly:
  v mm/s × 1/60 s = v sixtieths.
- The published millimetre is `floor(s / 60)` (Euclidean division). The representation is unique, so equal positions
  hash equally. It replaces today's signed truncation and signed remainder, whose pairs are not unique.
- **Range.**
  - `s` is kept within `[i64::MIN × 60, i64::MAX × 60 + 59]`, so the published millimetre fits `i64`.
  - The integrator saturates `s` at that range, as the fixture saturates position today; velocity saturates at `i64`.
  - Saturation is canonical: the same inputs saturate the same way on every target.
  - All intermediate arithmetic is checked `i128`.

**Frames.**
- The root frame is 0 and is its own parent.
- A **ship frame** is created with its ship and removed with it. The ship's exact position places the frame in the
  ship's own frame (its parent), so the frame moves with the ship.
- A **content frame** (stations, bodies, landing areas) comes from F3's world section, with a fixed translation in its
  parent. F1 has no content for them; it implements and tests the kind with a test ruleset's frames.
- A frame has:
  - an id (`u32`);
  - a parent;
  - an epoch (`u64`, from 1, advancing by one when its parent changes);
  - a kind: `Root`, `Content` or `Ship`, with its owner.
- **Limits** (§4 register):
  - frame depth at most 16 below the root;
  - at most 65,536 live entities per session.

  Both bound every sum and every decode.
- **Membership.** Every entity is a member of exactly one frame. A ship is a member of its parent frame, never of its
  own. The membership epoch advances by one on every frame change.

**Exact frame changes (`Reframe`).**
- **Snapshot.** All frame changes in a tick are computed from the state at the end of the previous tick, in the
  command stage (§2), before any motion of this tick. The transforms of a ship frame and its members are sampled at
  the same moment.
- **Position.** The entity's position is carried to the root by adding each ancestor frame's translation in sixtieths
  (a ship frame: its ship's `s`; a content frame: its translation × 60). It is then brought down into the new frame
  by subtracting that frame's chain the same way. Checked `i128` throughout. The depth bound keeps every sum far
  inside `i128`.
- **Velocity.** The velocity is changed by the same chain of ship-frame velocities (content frames do not move in F1).
- **Out of range.** If the result does not fit the position range or `i64` velocity, the reframe is **denied** and
  nothing changes.
- **Rotation.** While orientation is not canonical (until F4), every frame's rotation is the identity. F4 adds
  rotation to the transform, in this stage.
- **Cycles.** A frame cannot become its own ancestor: reframing a ship into its own frame or a descendant is denied.

**Registry operations.**
- **`Create`** takes a kind, content (ships), frame, position (mm) and velocity. The id is requested or minted:
  - **One id space.** Requested ids are any non-zero `u64`. This includes the game's existing full-width hashed
    identities (`SCGrants::FleetShipId`).
  - **Minted ids** come from a counter in canonical state, starting at 1. The mint takes the next value that is neither
    live nor tombstoned, skipping as needed. The skip is bounded by the number of live entities and tombstones, so a
    replay mints the same ids.
  - **A requested id** is denied while it is live, minted or not. A tombstoned id is re-created with its generation
    plus one.
  - **Exhaustion.** The counter, frame ids, generations and epochs are checked. When one would overflow, the operation
    is denied; nothing wraps, so a stale reference can never revive.
  - **Atomicity.** A create checks every precondition (content, frame, range, id, counters, the entity limit) before
    it allocates anything. A denied create changes no counter.
  - **Receipt.** It carries the id and the generation (§3).
- **`Destroy`.**
  - It removes the entity and records a tombstone (id, last generation).
  - Destroying a ship removes its frame. A ship whose frame still has members is denied; they must leave first.
  - Tombstones live for the session (Phase 2's `persistd` owns identity lifetime).
- **`Reframe`.** As above.

Phase 2's `persistd` mints cluster ids instead. The command shape stays.

**The test seat.** `Claim` and `Release` stay as the fixture's arbitration: a body claims a ship's test seat, the
first claim wins and the holder releases. Receipts keep their coverage. The real seat authority is the registrar
(WP-N5), which F1 does not change. A ship with a held test seat can be destroyed, and the seat goes with it.

**Content.**
- A ship's content names an **asset**: its vehicle section's id. Its companion sections (a `flight` section from F4,
  a quantum section later) are the sections of the other required kinds **with the same id**.
- The ruleset declares, per entity kind, the `(kind, schema)` pairs required. In F1 a ship requires `vehicle` only;
  F4 adds `flight`, F6 its quantum pair.
- **At session creation**, every asset in the bundle is checked:
  - each vehicle section has all its required companions;
  - no companion section lacks its vehicle section (no orphan `flight` with another asset's id);
  - the sections the ruleset requires of every session (none in F1; F3's world) are present.

  A failure is `UC_INCOMPATIBLE` before any session exists.
- **At `Create`**, the ordinal must name a vehicle section, else the create is denied. Session creation has already
  checked its companions.
- The ordinal is stable because the bundle digest pins the order. A reordered bundle is different content with a
  different digest.
- **Toy content.** The toy session's content becomes a synthetic bundle: the `uc-pack` fixtures' vehicle and platform
  frames (`crates/uc-pack/fixtures/`). `uc_create` without a pack uses it, and its digest is the toy pack digest. The
  session starts with an empty registry (the root frame only); scenarios and corpus cases create their entities.

**Dispatch skeleton.**
- `uc-rules` gets the modules `flight/`, `environment`, `quantum`, `landing` and `walk`, each empty.
- One dispatch runs the tick (§2). In F1 every stage but commands and integration is a no-op. F4–F8 fill their stage
  without reordering.

**Content view.** The rules read content through a read-only view of the session's bundle. This is a change to
`uc-core`'s `Ruleset` contract: an associated content type, passed by reference. The Orrery origin header stays, and
the change is noted in it.

## 2. A tick, and admission versus execution

**Admission** (`uc_submit`, any time before the target tick seals) checks only what cannot change before execution:
- record size and version;
- a known kind;
- a well-formed payload, with reserved bytes zero (§3);
- non-zero, increasing `source_seq` and `request_id` on the command's lane;
- `target_tick` after the sealed tick;
- queue capacity.

The codes are the existing ones: `ACCEPTED`, `DUPLICATE`, `LATE`, `FULL`, `BAD_COMMAND`.

**Execution** (at the sealed tick). Every accepted command gets exactly one terminal receipt.
- Preconditions are checked when the command executes, against the state left by the commands before it, never at
  admission:
  - the target is live;
  - the generation, the membership epoch and the frame are current;
  - the content and range are valid.
- A failed precondition is a terminal `STALE` (generation, membership epoch or frame no longer current) or `DENIED`
  (unknown entity, live requested id, cycle, range, limit, exhaustion, a held seat).
- A command accepted for a later tick therefore sees a destroy, a re-create or a reframe that happened in between.

**Tick order.**
1. **Commands**, in log order (admission order, which the authority fixes; VC-2). Each command is applied completely
   before the next: registry operations, reframes, thrust, claims and releases. So `Thrust; Reframe` and
   `Reframe; Thrust` mean what they say. A command for an entity created earlier in the same tick by a requested-id
   create executes against it. A minted id is learned from the receipt, so it is addressed in a later tick.
2. Environment sample (F5).
3. Model step (F4).
4. **Integration**: each entity's exact position moves by its velocity.
5. Contact (F4, F7).
6. Frame transitions generated by rules (F7, F8).

Stages 2–6 run per entity in persistent-id order through `uc-core`'s executor, as today. Cross-entity effects of
stages 2–6 travel as events consumed at the next tick (the existing contract). Stage 1 is world-level: it changes the
set of entities and the frame tree. Per-entity witnessing (Phase 3) will need stage 1's touched set; it is out of scope
here.

**Thrust supersession.** Within one tick, only the last accepted thrust of a lane applies, as today. Earlier ones get
`SUPERSEDED`.

**Lanes.** The duplicate lane is the header's `entity`:
- the subject of `Thrust`, `Reframe`, `Destroy`, `Claim` and `Release`;
- the requested id of a `Create`, or 0 for minted creates.

Lane 0 takes any number of concurrent minted creates under increasing sequence numbers. Lanes are kept in a map;
today's array of two goes. A receipt is correlated by `(lane, request_id)`.

## 3. Session ABI v3 (`ucsim`)

**Version.**
- `UC_ABI_VERSION` is 3. `uc_get_api` accepts major 3 only; a v2 client gets `UC_INCOMPATIBLE` before any session
  exists.
- A record whose version is not 3 is refused: `UC_BAD_COMMAND` for a command, `UC_INVALID` otherwise.
- The registrar records (`UcGrant*`, `UcSeatSpec`) keep their layout at version 3. Their arbitration corpus and the
  game's grant tests are rerun (exit check).

**Commands.** Layout, little-endian, 8-byte aligned, checked by Rust `size_of`/`offset_of` tests and C++
`static_assert`s:
- `UcCommandHeader`, 80 bytes, unchanged: `size`, `version`, `kind`, `frame`, `entity`, `generation`, `frame_epoch`,
  `authority_epoch`, `source_seq`, `request_id`, `target_tick`, `sample_ns`.
- A payload union of **96 bytes**. `UcCommand` is 176 bytes, and its `size` must equal that.

| Kind | Header `entity` / `generation` / `frame` / `frame_epoch` | Payload |
|---|---|---|
| `UC_THRUST` | subject, its generation, frame, membership epoch | `delta_v_mm_s[3]` (`i64`) |
| `UC_CREATE` | requested id or 0; 0; 0; 0 | `kind` (`u32`), `frame` (`u32`), `content` (`u32`), reserved `u32`, `pos_mm[3]`, `vel_mm_s[3]` (`i64`) |
| `UC_DESTROY` | subject, generation, frame, membership epoch | none |
| `UC_REFRAME` | subject, generation, frame, membership epoch | `frame` (`u32`), reserved |
| `UC_CLAIM`, `UC_RELEASE` | claimant body, generation, frame, membership epoch | `ship` (`u64`), `ship_generation` (`u64`) |

- Payload bytes beyond a kind's fields, and every reserved field, must be zero; otherwise `UC_BAD_COMMAND`.
- `authority_epoch` must be 1: one local authority in Phase 1, as today.
- An unknown kind is `UC_BAD_COMMAND`.
- **Later command kinds** (F4's pilot demand, F6's quantum orders) must fit the 96-byte payload and are announced by a
  capability bit. A kind that needs more is a new major.

**Receipts.** `UcReceipt` gains a `generation` and a `result` (`u64`). For a create, these are the id and the
generation; otherwise the subject's generation and zero. Receipt codes add none: `APPLIED`, `GRANTED`, `DENIED`,
`RELEASED`, `SUPERSEDED`, `STALE` and `CANCELLED` cover F1.

**Views.**
- `UcEntityView`:
  - entity, generation, kind, frame, membership epoch, authority epoch, content;
  - `pos_mm[3]` (`floor(s / 60)`) and `sub_mm[3]` (`s mod 60`, so the exact position is published);
  - `vel_mm_s[3]`;
  - the reserved orientation (four `i32`) and angular velocity (three `i64`), zero until F4;
  - the test seat holder;
  - the sample tick.
- `UcFrame`:
  - frame, parent, kind, owner entity, epoch;
  - the translation in its parent (`pos_mm[3]`, `sub_mm[3]`);
  - the reserved orientation.
- **Publications.** Entity and frame arrays are variable, in id order, sized by the caller's buffers under the
  existing `UC_TOO_SMALL` contract. An empty registry publishes zero entities and the root frame.

**The extension rule.** It is the same for every record crossing the boundary.
- **Inputs** (`UcConfig`, `UcCommand` header, `UcBuffers`, `UcCursor`, the grant records):
  - `size` must be at least the record's **v3.0 size**, the size this PR publishes;
  - a field beyond the caller's `size` is taken as zero;
  - bytes the library does not know, beyond its own size, must be zero, else the call is refused (`UC_INVALID`).
- **Outputs** (`UcPublication`, `UcStatus`, `UcSchedule`, `UcAdmission`, `UcGrantView`, `UcGrantAdmission`, the API
  table already):
  - the caller sets `size` (and `version`) in the output record before the call;
  - the library writes `min(caller size, own size)` bytes, zero-fills the rest of the caller's size, and sets `size` to
    what it wrote. It never writes past the caller's size.
- **Arrays.** `UcBuffers` carries a stride per array (in bytes, at least the element's v3.0 size). The library writes
  each element as an output record of that stride.
- **Optional arrays.**
  - A later package appends a `(pointer, capacity, stride)` triple to `UcBuffers` and a count to `UcPublication`,
    announced by a capability bit.
  - A caller whose `UcBuffers` is too short to hold the triple gets no such array, and no error.
  - `UC_TOO_SMALL` reports required counts only in the header fields the caller's size covers.
- **First extension (in F1, so the rule is tested with a real array).** Tombstones: the ids destroyed this tick, with
  their last generations. A client uses them to retire references. Capability bit `UC_CAP_TOMBSTONES`.
- **Tests.**
  - An old caller (v3.0 sizes, no tombstone triple) against this library, with guard bytes after every output.
  - A new caller with larger records than the library knows, simulated by the library's internal size parameter,
    with zeroed and non-zeroed tails.
  - Command input with a non-zero reserved byte.

**Checkpoint v3.** Every field that affects continuation:
- **Identity, checked on restore:**
  - the magic `UCN1CP03`;
  - the rules version and digest;
  - the pack digest;
  - the universe seed (it keys every tick's RNG).
- **State:**
  - the tick;
  - the event watermark;
  - the registry encoding (§4);
  - the lanes' duplicate marks, in lane order;
  - the pending commands as admitted, in admission order.
- **The publication history is not checkpointed.** A restore starts a new history revision, as today, so a reader's
  cursor resyncs.
- **Decoding is bounded and atomic.**
  - Every count is checked against the limits before allocation.
  - The decoded registry is validated before anything is installed:
    - the frame graph is acyclic and within the depth bound;
    - every ship frame has its live ship;
    - every member is in a live frame;
    - tombstones are disjoint from live ids;
    - the counters lie above every allocated value;
    - epochs and generations are at least 1;
    - every pending command passes admission against the restored marks.

  A failure leaves the session as it was.
- A v2 checkpoint is refused (`UC_INCOMPATIBLE`), as are a mismatched seed, rules or content.

**Header.** It is generated as today (`crates/ucsim/include/ucsim.h`) and staged into
`game/Source/ThirdParty/UcSimLib/include/` by `game/scripts/build_ucsim.ps1`.

## 4. Canonical encoding and the state hash

The state hash is BLAKE3 over a documented, length-delimited, little-endian encoding of the registry. It is specified
in `docs/04-persistent-universe.md` §3, beside the session contract, with golden bytes in a test. The parts, in order:
1. the encoding version (`u32`);
2. the counters: next minted id, next frame id;
3. tombstones: a count, then `(id, generation)` in id order;
4. frames: a count, then each frame in id order (id, parent, kind, owner, epoch, translation `i128` × 3);
5. entities: a count, then each entity in id order:
   - id, generation, kind, content, frame, membership epoch;
   - `s` as `i128` × 3, velocity `i64` × 3;
   - the seat holder;
   - the model-state tag, its length and its bytes.

Diagnostics print each part's own hash, so a differing witness names the part that differs.

## 5. Corpus and conformance

**Replay goes through the live path.** Today's runner preflights the log without stepping and admits each command
just before its tick. It cannot express early admission, pending commands or refused admissions. In v3:
- A corpus command carries `admit_after` (the sealed tick after which it is submitted) and `target_tick`.
- Each case lists expected admission codes, including refusals. A refused admission is a witness, not an abort.
- The runner submits each tick's commands through `admit`, in file order, then steps. It is the same code path that
  `uc_submit` and the live scheduler use. The preflight keeps only file-level checks: `admit_after` must not decrease.
- `UcCorpusTick` gains an admission hash, beside the state and receipt hashes.
- `uc_run_corpus` takes `UcCorpusCommand { admit_after, command }`.
- **Control.** A test submits the same commands through `uc_submit` and `uc_step` on an offline session and gets the
  corpus's rows.

**Cases** (`crates/uc-conformance/corpus/cases.json`; actions `create`, `destroy`, `reframe`, `thrust` (three axes),
`claim`, `release`):
- **Many entities.** At least 64 ships and bodies, created and destroyed over the run. Ids are re-requested after
  destruction (generation advance), and concurrent minted creates run on lane 0.
- **Frames.**
  - A body boards a moving ship, rides it and leaves it. Positive and negative fractional offsets are checked against
    hand-computed exact values.
  - A nested ship: a ship in a ship's frame, with a body in the inner ship.
  - Both crossing directions, in the tick the parent moves.
  - A reframe into the ship's own descendant is denied.
  - Positions near the range limits are saturated, or the reframe is denied.
- **Ordering.**
  - `Thrust; Reframe` and `Reframe; Thrust` in one tick.
  - A command admitted for a later tick across a destroy, a re-create and a reframe of its subject (`STALE`).
  - A same-tick requested-id create, then a command on it.
- **Admission.** Duplicate, late, full and malformed commands are refused. Stale and unknown targets are terminal
  receipts.
- **Identity.** A collision of a requested id with a live minted id; exhaustion at the counters' limits (from a
  crafted checkpoint); a denied create consuming nothing.
- **Checkpoint and restore** in the middle of each case. Pending commands and a non-zero seed are included. Hashes,
  admissions, receipts, events and the watermark are compared with the uninterrupted run. Malformed registries and a
  mismatched seed are refused.

**Witnesses.**
- `expected.json` and `perturbed.json` are re-baselined. Per WP-N2, the change is reviewed with the rule change: the
  PR lists each case's first differing tick and why.
- The perturbed comparator runs on both targets.
- `uc-bot` and `uc-conformance` read the new corpus.
- The arbitration corpus (registrar) is rerun unchanged.
- `scripts/check_determinism.ps1`: Windows equals Arch on every line.

## 6. Game (C++)

**In this PR: a port with no new behaviour.**
- `UCSimSession` and `UCSimSubsystem` read variable, id-ordered entity and frame arrays. The checks for exactly two
  ordered bodies (`UCSimSubsystem.cpp`) become checks of id order, sample tick and count limits.
- The toy session's debug content: at session open the subsystem creates the two debug bodies with `Create` (minted
  ids) and moves them as today. The debug actor draws every entity.
- The corpus runner (`UCSimCorpus.cpp`) feeds v3 corpus commands.
- RPC routes carry ids as decimal strings, both ways (`UCSimRpc.cpp`): JSON numbers lose `u64` ids above 2⁵³. A test
  round-trips an id with the high bit set.
- `UCSimTests`, `UCGrantTests`, `UCGrantPIETests` and `UCContactGateTests` build and pass. The RPC corpus run gives
  the corpus witnesses.

**For the package that gives ad hoc ships an identity** (requirements; not done here):
- It loads the scenario's bundle into the game's session and resolves a spawned class to its vehicle section. A class
  without one stays local, as today.
- **Identity from a terminal receipt.** `/ship/spawn` submits a `Create` with a lane and request id. The placement is
  usable only after the terminal receipt: `APPLIED` gives the id and generation, and the placement is stamped with them
  (a new stamping path; `StampPlacementShipId` consumes an existing identity). A denial, a failed placement or a lost
  receipt leaves the ship local and reconciles: a created entity whose placement failed is destroyed. Teardown destroys
  the entity.
- **Registrar fencing.** The registrar has no generation, and the game derives seat, door and lift keys from the ship
  id. Resources therefore key on the incarnation, `(ship id, generation)`, so a re-created ship never inherits the
  grants or door state of the destroyed one. Destroying a ship releases its grants first. A test re-creates a ship while
  its seat and a door are held, with delayed old-generation operations arriving.

## Exit check

- `cargo test --locked` on `uc-core`, `uc-rules`, `ucsim`, `uc-conformance` and `uc-bot`, with no warnings. This
  includes:
  - the layout assertions;
  - v2 refusal at `uc_get_api`, for a record and for a checkpoint;
  - the extension tests with guard bytes;
  - the canonical-encoding golden bytes;
  - the required-section tests: several assets; a missing companion; an orphan; an unknown ordinal; a reordered
    bundle under its own digest; a test ruleset requiring a kind for every session;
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
- **Session limits** (new, F1): 65,536 live entities and frame depth 16. They bound checkpoint decoding, publication
  sizes and reframe arithmetic. Provisional; re-measured in Phase 3 with the interest mesh.
- **Position representation** (new, F1): sixtieths of a millimetre per axis (the 1 mm lattice at the 60 Hz tick
  without rounding). Published as floor millimetres plus a sub-millimetre part.
- **Minted ids:** a counter from 1 in one id space with requested ids, skipping live and tombstoned ids.
- **The orientation slot** is reserved in the ABI; its quanta are F4's row.
- **Command payload:** 96 bytes; a larger command is a new major.
- No Orrery code or constants are copied. The `Ruleset` contract change is to copied code (`uc-core`), noted in its
  header.

## Not in F1

- Orientation, angular motion and flight (F4).
- Content frames from the world section, and their rotation (F3, F5).
- Walking (F8).
- Loading the scenario bundle into the game's session, and ad hoc ship identity (F10 / F9, §6).
- Network identity minting (Phase 2).
