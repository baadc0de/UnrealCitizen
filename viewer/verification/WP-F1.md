# WP-F1 verification — entity registry and session ABI v3

Brief: `docs/work-packages/WP-F1-entity-registry.md`. Contract: `docs/04-persistent-universe.md` §3 (session ABI v3,
registry encoding), §4 (register rows), `crates/ucsim/include/ucsim.h`.

## Design review (before implementation)

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f1-brief-terra.md`) | 11 | Revised: admission versus execution, replay through the live path, the extension rule, exact positions, the id space, content by asset, checkpoint contents, layouts; game identity moved to F9 |
| 2 | Terra (`out/review/f1-brief-terra2.md`) | 9 | Revised: per-command reframe snapshot, no thrust supersession, checkpoint invariants, lifetime limits, published sizes and strides, resync and lane receipts, holder incarnation |
| 3 | Astra (`out/review/f1-brief-astra3.md`) | 6 partial | Revised: identity slots, checkpoint ceiling, root exemption, optional lane receipts, aligned strides, frozen embedded records, C types, F9 recovery by matched receipt |
| 4 | Astra (`out/review/f1-brief-astra4.md`) | 2 | Revised: optional-array coverage by selected prefix; create payload types |

## Checks

| Check | Result |
|---|---|
| Rust tests | **Pass.** `cargo test --locked` on `uc-core`, `uc-rules`, `ucsim`, `uc-conformance`, `uc-bot` and `uc-pack`, no warnings. |
| `uc-rules` registry (`tests/world.rs`) | **Pass.** Covers the ordinals (first and last), the required sections, and the depth limit for a moved subtree. Also: live limit and churn past it (65,536 live, then 10,000 destroy-and-create); exhaustion of the mint cursor, a generation and the frame allocator, with nothing consumed; identity slots through destroy, re-create and restore; malformed restores refused (a cycle away from the root, a ship as seat holder, a tombstone of a live id, mint 0, other content frames, trailing bytes); content frames through a reframe; the canonical encoding's golden length (456 bytes) and digest (`72c6ee10…`). |
| `ucsim` ABI (`tests/session.rs`, unit tests) | **Pass.** v2 refused at `uc_get_api`, for a record and for a checkpoint. Also covered: boarding, riding and leaving a moving ship, with exact positions; shape-only admission with execution-time `STALE` and `DENIED`; the test seat fenced by incarnation; a ship with a member not destroyed; minted ids skipping requested ones; tombstones to a v3.1 reader; checkpoint with pending commands on one lane, a new lane without a receipt and a high requested id; atomic, refused restores (v2 magic, seed, rules); full queue and cancellation. The extension rule: an old (v3.0) caller compiled as its own structs with guard bytes; a new caller at larger strides with tombstones; mixed coverage, a 116-byte publication, a misaligned stride (193) and a dirty tail refused; a zero tail accepted; a two-command batch. Recovery of a create and a destroy receipt across history rollover and restore (`uc_lane_receipt`). Live scheduling and timing as before; the lane limit at admission. |
| Corpus | **Re-baselined and reviewed** (below). `uc-conformance`: replay equals the witnesses, the ABI path (`uc_run_corpus`) returns every golden digest, restore equals uninterrupted play in every case with a boundary, and the perturbed control names `case=thrust tick=2 entity=2 field=vel_mm_s`. A test keeps `log.json`, `perturbed.json` and `expected.json` equal to the scripts. |
| Determinism | **Pass.** `scripts/check_determinism.ps1`: Windows equals Arch on every line (identities, both contact witnesses, every corpus and arbitration tick), exit 0, `PASS 12 cases 61 ticks`. |
| Header | **Pass.** `game/scripts/build_ucsim.ps1 -CheckHeader`: generated and staged headers match. C `static_assert`s on every size and the layout table's offsets. |
| Game build | **Pass.** `UnrealCitizenEditor Win64 Development`; only the pre-existing warnings (`UCGrantSubsystem.cpp:421` C4701, `SCCookLibrary.cpp` C4457). |
| Game automation | **Pass.** `game/scripts/sim-tests.ps1 -Runs 2` (`out/f1/tests-2`; after the code review `out/f1/tests-4`, with no `UCSIM_TOY_CONTENT` warning): 40 tests per run (`UnrealCitizen.Sim.*`, `UnrealCitizen.Grants.*`, `SCBridge.Automation`), both runs green, exit 0. 36 sessions opened and 36 closed, `ucsim_threads=0` after every PIE Lifetime round, two clients and 40 repeated sessions. The first run found `RestartAfterBusy` still expecting the driver's first request to be request 1 of lane 1, which is now the toy create; fixed to requests 2 and 31. |
| RPC corpus in the game | **Pass.** `game/scripts/rpc/sim-corpus.ps1` (`out/f1/corpus`; after the code review `out/f1/corpus-2`): the corpus through `ucsim.dll` in the running game equals `uc-bot` on all 63 lines (identities, every corpus and arbitration tick, `PASS 12 cases 61 ticks`). The game's negative control names `case=thrust tick=2 entity=2 field=vel_mm_s`. |
| Step cost (information) | 1,000 entities (500 ships, a body aboard each), 2,000 ticks, release: **0.076 µs** per entity-tick on Windows, **0.073 µs** on Arch. Integration only; F4 owns §2.4's 3 µs budget. |

## Code review

**Terra r1** (`out/review/f1-code-terra.md`, fix first). Seven findings, all fixed:
1. **Lane receipts on restore.** A checkpoint could install a non-terminal code as a lane's latest receipt. Restore
   now accepts only terminal codes, with their result and generation invariants. Tested: `ACCEPTED`, `FULL`, an
   unknown code, a result on a `DENIED`, a foreign result and a generation beyond `u32`, each refused atomically.
2. **Toy content at session open.** What a busy session leaves unsubmitted now goes with the next frame's batch, in
   order. Every create is a tracked request. A lost create receipt is recovered with `uc_lane_receipt`. A create not
   admitted or not applied counts as a toy-content failure, is logged (`UCSIM_TOY_CONTENT`) and is reported in the
   metrics. `RestartAfterBusy` opens a session while busy: the three creates wait, then apply, with no failure. When a
   later request of a toy lane has replaced the create's lane receipt (a test submits on body 2 before the first
   latch), the baseline decides. In a fresh session only this game creates the toy ids, so the id live at generation 1
   is the create's.
3. **RPC ids.** An invalid id is refused, no longer read as body 1. A number must be whole and at most 2^53, larger ids
   go as strings. `UnrealCitizen.Sim.Ids` exercises the routes' parser (`UCSimGame::EntityId`) with a high-bit id, a
   fraction, a negative, a large number, a word and an overflow.
4. **Expired live thrust.** Its `STALE` receipt now carries the subject's generation at execution, tested across a
   destroy and a re-create (generation 2).
5. **Restore witnesses.** Each witness row now also carries:
   - the tick's events and the event watermark;
   - a hash of every lane's marks and latest receipt;
   - the four registry part hashes.

   The corpus runs under a non-zero seed (`CORPUS_SEED`). A restore at **every boundary of every case** equals
   uninterrupted play on all of these.
6. **Golden bytes.** The registry encoding is pinned byte for byte, written from the specification. A change to each
   part changes that part's hash alone. A comparison names `registry.<part>`.
7. **Published constants.** Every record's v3.0 size and the checkpoint ceiling (`UC_CHECKPOINT_MAX_BYTES`,
   363,354,388 bytes) are in the header, checked against `size_of` and the computed ceiling at compile time.

Also found in the author's own pass: a restore accepted an extra content frame the content does not give. It is now
refused, with a test.

**Terra r2** (`out/review/f1-code-terra2.md`, fix first). Six findings, all fixed:
1. **A busy lane-receipt lookup decided a create.** Create recovery is now a pure decision, `UCSim::RecoverCreate`
   (`UnrealCitizen.Sim.RecoverCreate`):
   - a busy lookup decides nothing and is asked again next frame;
   - the lane receipt decides when it is the create's own (a `DENIED` stays denied whatever the baseline shows);
   - only a later request's receipt defers to the baseline.
2. **Malformed successful receipts.** A result now needs a generation of at least 1, and an applied lane-0 receipt
   needs its minted id. Both are tested with atomic refusals.
3. **RPC ids.** `null` is refused, no longer treated as absent. A JSON number must be whole and at most 2^32 − 1: below
   that a double still tells a fraction, and no token can round into the range. Tested: `null`, 2^53 + 1 (which parses
   as 2^53), and 2^32 − 1 accepted.
4. **A terminal batch error dropped toy creates uncounted.** Each discarded create is now counted and logged.
   `UnrealCitizen.Sim.PIE.ToyContentPartial` opens a session busy, and its next batch submits partway:
   - when the batch is then busy, the rest is kept and all three creates apply, with no failure;
   - when it then fails, the two discarded creates are counted.
5. **`UcAdmission`** publishes its size (`UC_ADMISSION_SIZE_V3_0`, 48), asserted against `size_of`.
6. **Event identity.** Event witnesses now carry `authority_epoch` and `tick`. A test perturbs each event field and gets
   it reported.

**Astra r3** (`out/review/f1-code-astra3.md`, fix first). Four findings, all fixed:
1. **A fractional token rounded to a whole id.** The JSON parser rounds `1.00000000000000001` to `1.0` before any
   check. RPC ids are therefore decimal strings only, and a JSON number is refused. The test parses raw bodies: the
   rounded token is refused, and a high-bit string is exact.
2. **A recovered create reported another request's tick.** When the baseline decides, the create's tick is its own
   target tick, not the later request's (a unit test with the two on ticks 7 and 12).
3. **The partial-submit hook could be used up without effect.** It stays armed through a busy call that submitted
   nothing. `ToyContentPartial` asserts it fired after exactly one command in both scenarios.
4. **`ToyContentPartial` could crash on a missing request.** Every lookup is now guarded with `TestNotNull`.

The `tests-5` logs show the discards as `outcome=applied`. That was a logging fault, fixed before `tests-6`: return codes
and receipt codes share numbers (7 is both `UC_STOPPED` and `UC_APPLIED`), and a discard was named with the receipt
names. It now reads "discarded: the batch's submit returned stopped". After r3: `sim-tests.ps1 -Runs 2` (`out/f1/tests-7`) passes, 42 tests per run, and the only toy-content warnings are those two discards.

After r2: `sim-tests.ps1 -Runs 2` (`out/f1/tests-5`) passes, 42 tests per run, 39 sessions opened and closed. The only
`UCSIM_TOY_CONTENT` warnings are the two discards that `ToyContentPartial` provokes. The RPC corpus (`out/f1/corpus-3`)
equals `uc-bot` on all 63 lines, and `check_determinism.ps1` is equal on both targets.

## Corpus review (WP-N2: hashes reviewed with the rule change)

Every hash changes: the state is a new registry, and the old two-body cases are gone. The cases are authored in Rust
(`crates/uc-conformance/src/scripts.rs`) and resolved into `corpus/log.json`. Each witness below was checked against
a hand computation or the script's intent.

- **`frames`** (12 ticks, restore after 6). Ship 10 at (1000, −2000) moving (90, −45) mm/s; body 20 at (1000, 500).
  - Tick 2, the body boards: −1.5 mm and 2500.75 mm relative to the ship, then one tick of the relative velocity
    (−90, 45): (−3, 2501 + 30/60). Its root position stays (1000, 500) through tick 3.
  - Tick 4, into the nested ship 11 (at 200.5 in 10's frame, 30 mm/s): (−205, 2502.25), then a tick at (−120, 45):
    (−207, 2503).
  - Tick 5, a ship created and entered in one tick: the body's root position stays at 1000 mm height.
  - Tick 7, ship 10 is moved into ship 30's frame, then body 20 to the root, in that order: it lands at (1000, 500)
    with zero velocity.
  - Tick 8, two reframes of one entity: membership 4.
  - Tick 9, a cycle is denied. A body at the top of the range saturates at `i64::MAX` mm + 59/60.
  - Tick 11, a reframe that would leave the range is denied.
- **`ordering`** (8 ticks, restore after 4).
  - Thrust-then-reframe and reframe-then-thrust both give −55 mm/s relative (no rotation yet).
  - Commands admitted at tick 2 for tick 6 are `STALE`: one subject left the ship, the other was destroyed and
    re-created (generation 2).
  - Body 3 leaves at exactly 15/60 mm.
  - A same-tick requested-id create and a thrust on it both apply.
- **`thrust`.** Three-axis increments. A valid thrust and then a stale one in one tick: the first applies, and the
  second is `STALE`.
- **`admission`.** Refused at admission and witnessed: a duplicate, a late command, a v2 record, a non-zero reserved
  byte, and the 129th command of a full queue. Decided at execution: a never-created target is `DENIED`, a stale
  generation is `STALE`. The 128 minted creates take ids 2–129.
- **`identity`** (10 ticks, restore after 5).
  - Minted 1, 2, 4, 5 around a requested 3.
  - A collision with minted 4 is `DENIED`.
  - 3 is re-created at generation 2; a high id is `u64::MAX − 7`.
  - 32 ships, a body aboard each; destroys of ships with a member are `DENIED`.
  - Re-requested ids come back at generation 2; the next mint is 6.
- **`seat`** (8 ticks, restore after 3).
  - The first claim is `GRANTED` and the second `DENIED`.
  - The holder is destroyed and re-created: the seat is vacated, and the old incarnation's late release is `STALE`.
  - A ship with a member: its destroy is `DENIED`, then `APPLIED` after the member leaves.
- **`coast`.** 7 and −1 sixtieths per tick.

## As built, against the brief

- **Toy content in the game.** Requested ids 1 and 2 (bodies, ±60 mm/s) and 3 (the seat ship). The old toy's claims
  and releases keep their outcomes.
- **Lane 1's first request is the toy create**, so the driver's samples start at request 2:
  `UnrealCitizen.Sim.PIE.RestartAfterBusy` looks for requests 2 and 31.
- **Tested in `uc-rules` and `ucsim` unit tests, not in the corpus:** exhaustion, churn and identity slots (`uc-rules`),
  and the lane limit (a `ucsim` unit test).
- **RPC ids** are decimal strings in `/sim/submit`, `/sim/wait` and `/sim/state`. A JSON number is refused (Astra r3).
  `UnrealCitizen.Sim.Ids` round-trips an id with the high bit set.
