# WP-F1 — Entity registry and session ABI v3

Phase 1, wave 1 (`docs/work-packages/WP-F0-phase1-plan.md`). The rules fixture holds two bodies on one axis
(`uc-rules/src/lib.rs`: `BODIES`, `x_mm`, `vx_mm_s`), and the session ABI is one-dimensional (`ucsim/src/records.rs`:
`UcThrust.delta_vx_mm_s`, `UcEntityView.x_mm`). F1 replaces them with:
- a registry of entities keyed by persistent id, with generations;
- a frame tree;
- three-dimensional positions and velocities;
- a rules dispatch skeleton that F4–F8 fill;
- session ABI v3.

Every later Phase 1 package builds on these.

## Deliverables, in order

1. **PR 1: the core.**
   - Covers `uc-core`, `uc-rules`, `ucsim` (ABI v3, checkpoint v3), `uc-conformance` and `uc-bot`.
   - The game's C++ is ported to ABI v3 in the same PR, so the committed header, the staged library and the game
     always agree.
   - The corpus is re-baselined.
2. **PR 2: the game side.**
   - Ad hoc ships get a persistent identity from the authoritative create command, which closes WP-N5's open item:
     `/ship/spawn` ships are local today.
   - The `/sim` routes for create, destroy, reframe and motion are added.
   - The PIE corpus and Lifetime runs are repeated on ABI v3.

## 1. Canonical state (`uc-rules`)

**Entities.** Each entity has:
- a persistent id (`PersistId`, `u64`) and a generation (`u32`);
- a kind: `Ship` or `Body`. `Body` is a point entity for walkers and props until F8 gives walkers a capsule;
- its content: the index of its section in the session's pack bundle. Bundle order is fixed by the pack digest the
  session pins, so the index is stable. It is zero for a `Body`;
- its frame and a membership epoch;
- a position (`i64` mm per axis) with a sub-millimetre remainder per axis (sixtieths of a millimetre, as the fixture
  keeps today);
- a velocity (`i64` mm/s per axis);
- a test seat owner (below).

Orientation and angular velocity are **not** canonical state in F1. F4 defines their quanta (§4 register, row
"orientation and angular-rate quanta") and adds them to the state. ABI v3 reserves their fields (§3), so F4 changes
the state hash but not the ABI major.

The flight model's own state (`WP-F0` "Flight-model seam": tagged with the model's identity, encoded by its codec,
hashed and checkpointed) is also F4's. F1 provides a per-ship slot for it, empty in F1, with its tag and length in the
encoding.

**Frames.**
- The root frame is 0 and is its own parent.
- Each ship has one frame, created with the ship. The ship's pose places the frame in the ship's parent frame, so the
  frame moves with the ship.
- Static frames (stations, bodies, landing areas) come from F3's world section. F1 has no content for them. The frame
  tree takes them as content-defined frames with a fixed translation in their parent; F3 fills them.
- A frame has an id (`u32`), a parent, an epoch and a kind (`Root`, `Content`, `Ship`, with its owner). The epoch
  advances by one whenever its parent changes.
- **Frame membership.**
  - An entity's membership epoch advances by one on every frame change.
  - A command carrying an older membership epoch is refused as stale. Admission already applies this rule shape,
    today against a constant 1.

**Frame transitions in F1.**
- A `Reframe` command moves an entity into another frame. F7 and F8 later generate these from rules: boarding,
  leaving a hangar.
- The position is re-expressed exactly in sixtieths of a millimetre through the frame chain, so no rounding occurs.
- The velocity becomes relative to the new frame: the ship frames' velocities are subtracted along the chain.
- While orientation is not canonical (until F4), every frame's rotation is the identity. F4 adds rotation to the
  transform.
- A frame cannot become its own ancestor; such a reframe is denied.

**Registry operations.** All registry operations are commands with receipts, applied in log order at the start of
their tick, before entity steps:
- **`Create`.** Takes a kind, content, frame, position and velocity.
  - The id is either requested or minted.
  - A **minted** id comes from a canonical counter in the registry state, so a replay mints the same ids. It starts
    above the range reserved for requested ids: the high bit is set.
  - A **requested** id is a ship's persistent identity, for example from the Garage. It is denied while that id is
    live. After a `Destroy`, a re-create advances the generation.
  - Destroyed ids keep their generation, as a tombstone in canonical state.
  - The receipt carries the id and the generation.
- **`Destroy`.** Removes the entity.
  - A ship that still has members cannot be destroyed: the request is denied, and the members must leave first.
  - The ship's frame is removed with the ship.
- **`Reframe`.** As above.

Phase 2's `persistd` mints cluster ids instead. The command shape stays.

**Motion in F1.**
- A scripted three-axis velocity increment (`Thrust`, mm/s per axis) is the test motion source. F4's demand under
  the seam replaces it for ships. The model-independent fixtures keep it ("Flight-model seam", witnesses).
- The shared integrator moves each entity by its velocity each tick, per axis, with the remainder rule the fixture
  uses today. It saturates as today. It is the seam's step 3.

**The test seat.** `Claim` and `Release` stay as the fixture's arbitration on a ship (first claim wins, the holder
releases), so receipts keep their coverage. The real seat authority is the registrar (WP-N5), which F1 does not
change.

**Dispatch skeleton.**
- `uc-rules` gets the modules `flight/`, `environment`, `quantum`, `landing` and `walk`, each empty.
- One dispatch runs the seam's tick order:
  1. registry operations;
  2. environment sample;
  3. model step;
  4. integration;
  5. contact;
  6. frame transitions.
- In F1 every stage but registry operations and integration is a no-op. F4–F8 fill their stage without reordering.

**Content view.** `step` gets read-only access to the session's content: the pack bundle under its digest. This is a
change to `uc-core`'s `Ruleset` contract, an associated content type passed by reference. `uc-core` keeps its Orrery
origin header, and the change is noted in it.

## 2. Executor and ordering (`uc-core`)

- Entities step in persistent-id order, as today. Cross-entity effects travel as events consumed at the next tick
  (the existing contract).
- The registry stage is world-level: creation, destruction and reframing change the set of entities and the frame
  tree. It runs before the entity steps, in admission (log) order, and its outcomes are receipts and events like any
  other.
- The state hash is BLAKE3 over a canonical encoding of the whole registry:
  - the counters (next minted id, next frame id);
  - the tombstones, in id order;
  - the frames, in id order;
  - the entities, in id order.

  The encoding is defined in the PR and documented in `docs/pu/simulation-pack.md`'s sibling, the session contract
  section of `docs/04-persistent-universe.md` §3.

## 3. Session ABI v3 (`ucsim`)

**Version.**
- `UC_ABI_VERSION` becomes 3. `uc_get_api` accepts major 3 only; a v2 client gets `UC_INCOMPATIBLE` before any
  session exists.
- Every record's `version` field must be 3. A v2 record is refused as malformed, with `UC_BAD_COMMAND` or
  `UC_INVALID`.

**Commands.** `UcCommandHeader` is unchanged in layout; the entity, generation and frame-epoch fields now mean what
they say. The payload becomes a union of fixed size:

| Kind | Payload |
|---|---|
| `UC_THRUST` | `delta_v_mm_s[3]` |
| `UC_CREATE` | `persist_id` (zero mints), `kind`, `frame`, `content`, `pos_mm[3]`, `vel_mm_s[3]` |
| `UC_DESTROY` | none |
| `UC_REFRAME` | `frame` |
| `UC_CLAIM`, `UC_RELEASE` | none |

**Admission.**
- The target entity must be live, and the generation and membership epoch must be current. A create names no live
  entity.
- Per-actor duplicate tracking becomes a map keyed by entity; it was an array of two.
- Queue capacity and late and stale rules are unchanged.

**Views.**
- `UcEntityView`:
  - entity, generation, kind, frame, membership epoch, authority epoch, content;
  - `pos_mm[3]`, `vel_mm_s[3]`;
  - the reserved orientation (four `i32`) and angular velocity (three `i64`), zero until F4 defines them;
  - the test seat owner;
  - the sample tick.
- `UcFrame`:
  - frame, parent, kind, owner entity, epoch;
  - the translation in the parent (`pos_mm[3]`, a ship frame's being its ship's position);
  - the reserved orientation.
- Publications already carry frame and entity counts. The fixture's fixed two-body array becomes variable, sized by
  the caller's buffers with the existing `UC_TOO_SMALL` contract.

**Extensions without a new major.** Later packages add record arrays: F4's and F9's actuation summary, the
capability results ("Flight-model seam"). Each is added by:
- appending a field to `UcBuffers` and `UcPublication`, with the record sizes grown;
- announcing the field with a capability bit (`UC_CAP_*`).

Old callers see the old size, which the `size` fields already make detectable. F1 writes this rule into §3 and tests
it with one empty extension.

**Unchanged.**
- The registrar records (`UcGrant*`, `UcSeatSpec`) keep their layout, at version 3.
- Their one-dimensional walking pose (`UcGrantView.x_mm`, the `UC_POSE` resource) is F8's, which replaces walking
  samples.

**Required sections** (`WP-F0` "Flight-model seam", pack data).
- The ruleset declares, per entity kind, the `(kind, schema)` pack sections an entity of that kind needs. In F1 a
  ship needs its `vehicle` section; F4 and F6 add their pairs.
- The session starts with an empty registry (the root frame only); the scenario creates its entities with `Create`.
- Session creation refuses, with `UC_INCOMPATIBLE`, a bundle that lacks a section the ruleset requires of every
  session. There is none in F1; F3's world section will be one.
- A `Create` whose content lacks a section its kind requires is denied.
- Tests cover both refusals, with a test ruleset requirement for the session-level one.

**Checkpoint v3.** A checkpoint holds:
- the rules version and digest, the pack digest and the tick;
- the registry encoding (§2);
- the pending commands;
- the per-entity duplicate marks.

A restore checks every identity before it applies anything. A v2 checkpoint is refused.

**Header.** It is generated as today (`crates/ucsim/include/ucsim.h`) and staged into
`game/Source/ThirdParty/UcSimLib/include/` by `game/scripts/build_ucsim.ps1`.

## 4. Corpus and conformance

- **Toy content.** The toy session's content becomes a synthetic bundle with vehicle sections (the synthetic contact
  frames the contact corpus already uses), so corpus ships reference real sections. `uc_create` without a pack uses
  it, and its digest replaces the toy pack digest.
- `crates/uc-conformance/corpus/cases.json` gets the new actions:
  - `create`, with a requested or minted id;
  - `destroy`;
  - `reframe`;
  - `thrust` as three axes;
  - `claim` and `release`.
- New cases:
  - **Many entities.** At least 64 ships and bodies, created and destroyed over the run, with ids re-requested after
    destruction (generation advance).
  - **Frames.** A body boards a moving ship, rides it and leaves it, with exact positions checked against a
    hand-computed expectation. A reframe into its own descendant is denied.
  - **Stale and mismatched commands.** Old generation, old membership epoch, an unknown entity, a create of a live id.
  - **Checkpoint and restore** in the middle of each of the above.
- The witnesses (`expected.json`, `perturbed.json`) are re-baselined. The hashes change, and per WP-N2 the change is
  reviewed together with the rule change: the PR lists each case's first differing tick and why.
- `uc-bot` and `uc-conformance` read the new corpus; the arbitration corpus (registrar) is untouched.
- `scripts/check_determinism.ps1`: Windows equals Arch on every line.

## 5. Game (C++)

**PR 1: a port with no new behaviour.**
- `UCSimSession` and `UCSimSubsystem` read variable entity and frame arrays.
- The debug actor draws every entity.
- The corpus runner (`UCSimCorpus.cpp`) feeds v3 commands.
- `UCSimTests` and `UCContactGateTests` use ABI v3.
- The `-Game` automation and the RPC corpus run (`game/scripts/rpc/`) pass on the new library.

**PR 2: identity for ad hoc ships.**
- `/ship/spawn` submits a `Create` to the game instance's sim session. The receipt's id and generation become the
  placed ship's identity (`StampPlacementShipId`), so its seats, doors and lifts use the registrar like a prepared
  ship's.
- `/ship/despawn` submits `Destroy`.
- New `/sim` routes: `create`, `destroy`, `reframe`, `thrust`.
- PIE Lifetime and the grant tests are repeated.
- Cargo boxes stay local: cargo transactions are not part of Phase 1.

## Exit check

PR 1:
- `cargo test --locked` on the canonical crates, `ucsim`, `uc-conformance` and `uc-bot`, with no warnings. This
  includes:
  - v2 refusal at `uc_get_api`, for a record and for a checkpoint;
  - the extension-size rule.
- The corpus is re-baselined and reviewed; `scripts/check_determinism.ps1` is equal on both targets.
- The editor build and `UnrealCitizen.Sim` automation are green. The RPC corpus run in the game gives the corpus
  witnesses.
- Step cost is recorded with 1,000 entities, for information: µs per entity-tick, Windows and Arch. F4 owns the 3 µs
  budget of §2.4.

PR 2:
- An ad hoc Golem gets an identity and its seat claim goes through the registrar. A despawned and re-spawned ship
  with the same requested id has the next generation.
- The PIE Lifetime check passes.

## Register (§4)

- **Frame and id widths:** adopt, as the F0 plan says (`u32` frames, `u64` persistent ids, `u32` generations).
- **Minted ids:** high bit set, counter in canonical state (new, F1).
- **The orientation slot** is reserved in the ABI; its quanta are F4's row.
- No Orrery code or constants are copied.

## Not in F1

- Orientation, angular motion and flight (F4).
- Static frames from content and their rotation (F3, F5).
- Walking (F8).
- Loading the merged scenario bundle into the game's session (F10, or the first package that needs it).
- Network identity minting (Phase 2).
