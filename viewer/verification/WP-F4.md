# WP-F4 verification — the flight-model seam and the reference model (PR 1), swept contact (PR 2)

Brief: `docs/work-packages/WP-F4-flight-rules.md`. Contract: `docs/04-persistent-universe.md` §3 (session ABI v3.2,
registry encoding version 2, checkpoint v4) and §4 (register rows), `crates/ucsim/include/ucsim.h`. PR 2 (swept contact)
is designed and reviewed after this PR; F4 is done only when it passes.

## Design review (before implementation)

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f4-brief-terra.md`) | 9 | Revised: exact lattice, rounding points, canonical quaternion, rotating frames, canonical pilot and expiring demand, precision mode, exact controller, ABI v3.2 layouts, PR 2 scope |
| 2 | Terra (`out/review/f4-brief-terra2.md`) | 9 | Revised: operation-by-operation rounding table, w-unit angular lattice, carried children, pilot fences and trusted `UC_PILOT`, the non-overshooting cap, exact hold and hover, creep oracle, ABI offsets |
| 3 | Astra (`out/review/f4-brief-astra3.md`) | 7 | Revised: per-tick cross-product coefficient, exact admitted ranges, norm-divided matrix, admission bounds, explicit `Hold`, a pilot that keeps its epoch, rational creep oracle, exact angular publication |
| 4 | Astra (`out/review/f4-brief-astra4.md`) | 5 | Revised: Euclidean error recurrence and in-link rounding order, mode-aware capabilities with an exact homogeneous gravity test, renewal keeps the epoch, one boost rounding order, parent-frame hold error |
| 5 | Astra (`out/review/f4-brief-astra5.md`) | 1 wording | **Implement** |

## Checks

| Check | Result |
|---|---|
| Rust tests | **Pass.** `cargo test` on `uc-pack`, `uc-protocol`, `uc-core`, `uc-rules`, `ucsim`, `uc-conformance`, `uc-bot`. |
| `uc-rules` flight (`tests/flight.rs`, 20 tests) | **Pass.** Pilot epochs (delayed copies, clear then delayed grant, restore while vacant, newer grant kept); demands need the current occupied pilot (zero pilot denied, wrong tuple stale), renewal continues, handoff stops the old demand in the same tick, expiry brakes to an exact hold; a re-created ship has no pilot. Precision mode reaches and holds 1 mm/s exactly, both `i64` endpoints clamp to SCM (203 m/s, beyond `i32`). Targets by mode and the cap. Hold and hover share the exact gravity test: below, at and above the +Z limit, rotated (nose up), boost's larger box through the effective mode, a direction with no thrust, and `hover ⇒ hover_if_turned` over 5,000 random cases. Angular control: R7 exact in one tick, the rate limit, braking to an exact zero, then a constant orientation. Rotating frames: 1 m at 1 °/s gives 1,047,198 v-units (0.0174533 m/s), the body takes the ship's spin, back aboard within the bound; three nested rotating ships against an independent `f64` calculation (within 8 units) and back within 16; the 2⁵² offset bound; swapped ids give identical motion. Substitute model: runs, restores, is refused by the reference model's restore and vice versa, distinct rules identity, content without `flight` refused by both. Parameter bounds refuse oversized content. |
| `uc-rules` unit tests | **Pass.** Rounding helpers (ties at every rounding), the cap never overshoots (exhaustive small cases and 2⁴⁰), the cross-term constant derived from π, restored norms give exact matrices (`(0,0,0,2³⁰+7)` identity, `(2³⁰+7,0,0,0)` `diag(1,−1,−1)`), canonical sign, 2,000 random round trips plus review r4's counterexample within the Euclidean recurrence, review r4's gravity counterexample refused, the lattice's admitted range. |
| Registry encoding v2 | **Pass.** `canonical_encoding_golden_bytes` rewritten from the specification in `docs/04` §3 (orientation, angular velocity, pilot, latched demand, actuation, the reference model's tag); the expected bytes compute the reference model's braking independently. |
| Data match, synthetic (CI) | **Pass, every row.** Gating R1, R2 ±X, R3, R7 (3 axes); reported R4 (3), R5 (6), R6 (6). Through the session's publications (`ucsim/tests/flight.rs`, `UcMotion` read by `uc_read`, with the published velocity checked against an independent half-away rounding every tick) and at the rules level (`uc-rules/tests/flight.rs`). WP-F2 §3's procedure; expected values calculated independently from the record fields (`uc-rules/tests/support/data_match.rs`). |
| Data match, real ships (prep) | **Pass, every row.** `cargo test -p scviewer-core --test flight_match -- --ignored --nocapture` (`out/review/f4-data-match.txt`): the C2, Golem and Gladius from the LIVE archive, each in a pack loaded with `uc_create_with_pack` and measured from the publications. Gating: 7 rows per ship, all pass (top speeds exact to the v-unit, R7 exactly 400 °/s² in one tick). Reported: R4–R6, 15 rows per ship, all within tolerance. |
| Docking creep | **Pass.** 1, 7 and 30 mm/s on the body axes, yawed 30° and rolled 45°, reversing every 20 s for 10 minutes, against the exact rational oracle, through the session (`docking_creep_through_the_session`: the exact position read as `pos_mm × 3,600,000 + s_um3600`) and at the rules level: worst **258 s-units (0.00007 mm)** against the predicted budget of **93,908 s-units (0.026 mm)**; the published millimetre within one of the oracle's. |
| Determinism vectors | **Pass.** A ship stationary 10 minutes is bit-identical; checkpoint mid-flight replays equally (6,000 ticks of mixed modes and turns); coordinates near 2⁷⁰ s-units with negative values; the corpus `pilot`, `modes`, `turn`, `rotating`, `creep` cases under both models. |
| `ucsim` ABI | **Pass.** v3.2 arrays (exact motion, actuation with pilot), v3.1 callers without them, mixed coverage refused, guard bytes; the trusted pilot path through a bound session (`tests/pilot.rs`): a caller's `UC_PILOT` refused, a demand naming another actor refused, the registrar's grant reaches the ship, a renewal changes nothing, a release clears the pilot and the ship brakes even with the caller queue full, no receipts for system commands; a re-created ship does not inherit its predecessor's lease; a transition keeps log order with a demand for the same tick, in both orders. |
| Corpus | **Re-baselined and reviewed.** F1's scripts are unchanged; their moving ships now brake (no pilot), so their witnesses changed. New cases: `pilot`, `modes`, `turn`, `rotating`, `creep`, each checked by hand (receipts, refusals, braking, the cap, the rotated creep velocity, ω × r on leaving the spinning ship, the denied 1,300 km offset). `expected-substitute.json` holds the same log under the substitute model. |
| Determinism | **Pass.** `scripts/check_determinism.ps1` (`out/review/f4-determinism.txt`): Windows equals Arch on every line, including the substitute model's replay, exit 0. |
| Header | **Pass.** `cargo run -p ucsim --example header -- --check`; C `static_assert`s on the new records and offsets. |
| Step cost | 1,000 ships flying and turning on every measured tick (the demand refreshed each tick and reversed every 300), 2,000 ticks, release, per-tick samples: Windows **0.29 µs** mean, **0.37 µs p99** per entity-tick; Arch **0.23 µs** mean, **0.26 µs p99**; against §2.4's 3 µs at p99. |
| Game build | **Pass.** `UnrealCitizenEditor Win64 Development`; only the pre-existing `UCGrantSubsystem.cpp:421` C4701 warning. |
| Game automation | **Pass.** `game/scripts/sim-tests.ps1 -Runs 2` on the final library (`out/f4/tests-4`, source `24d36cf`): 42 tests per run, both green, 39 sessions opened and closed. The first run (`out/f4/tests-1`) found `UnrealCitizen.Sim.Corpus` still expecting F1's twelve cases; there are seventeen (twelve corpus logs, five arbitration traces). |
| RPC corpus in the game | **Pass.** `game/scripts/rpc/sim-corpus.ps1` (`out/f4/corpus-2`, source `24d36cf`): the corpus through `ucsim.dll` in the running game equals `uc-bot` on all 329 lines; the negative control names `case=thrust tick=2 entity=2 field=vel_mm_s`. The substitute model's lines are compared across targets only. |

## Code review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f4-pr1-terra.md`) | 8 | Fixed: trusted transitions outside the caller capacity; a re-created ship's registrar floor; overflow-free restore (`i64::MIN` rates), thrust and corner checks; the position in the seam's kinematics (a probe model reads it); data match and creep through the publications; the cost measured flying, as p99 |
| 2 | Astra (`out/review/f4-pr1-astra2.md`) | 4 | Fixed: transitions in the one admission-ordered queue (log order kept), the floor read at the destroy tick, the p99 figures, an exact rounding check |
| 3 | Astra (`out/review/f4-pr1-astra3.md`) | 4 | Fixed: the destroy floor read inside the registrar's locked advance (no other session's grant can fall between), system pilot payloads fully initialised, system events without an actor, `cancel` publishes only caller cancellations |
| 4 | Astra (`out/review/f4-pr1-astra4.md`) | 1 comment | **Merge.** The `advance` comment corrected (it panics when poisoned, as before) |

## PR 2: swept contact

**Design review** (before implementation; `docs/work-packages/WP-F4-flight-rules.md` §6):

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f4b-design-terra.md`) | 6 | Replaced the time-of-impact sweep (no outward normal in overlap, no angle-independent bound, `i32` query) |
| 2 | Terra (`-terra2.md`) | 6 | The plane rule was unsound beside an edge; Q budget and slack corrected |
| 3 | Astra (`-astra3.md`) | 6 | Interval coverage from the start gap; true-intersection class; per-axis curvature |
| 4 | Astra (`-astra4.md`) | 5 | World turn axis; commit check with start-pose fallback; certified classes |
| 5 | Astra (`-astra5.md`) | 4 | Certified side from the exact centre; checked arithmetic; zero velocities on fallback |
| 6 | Astra (`-astra6.md`) | 3 | Guarantees scoped to the floor; narrow-phase side |
| 7–8 | Astra (`-astra7.md`, `-astra8.md`) | wording | **Implement** |

**Checks:**

| Check | Result |
|---|---|
| Rust suite | **Pass** (`cargo test --workspace --no-fail-fast`), except `scbridge-ffi --test shell`, which needs Python on PATH (this machine has only the Store alias; untouched by F4). |
| `uc-rules` contact (`tests/contact_flight.rs`, 18 tests, and `hull.rs` unit tests with the review witnesses) | **Pass.** A 1,010 m/s descent stops 22 mm above the deck, never below C while the pilot pushes down, and rests at 7.5 mm. A grazing pass keeps exactly 50 m/s along the deck for every tick at speed (308 m travelled) while pressing in. Resting contact: slide, yaw about the deck normal and lift-off proceed; pushing in does not. A box 1 mm beside a wall's edge cannot slide into it (both windings). Turning toward a wall with an offset centre stops at 0.6°; away turns freely to 84°. Initial intersection: in is removed, along and out proceed, out ends clear (both windings). A translated environment gives identical results. A closed aperture blocks; an open one does not. No contact in the root frame or against grid volumes. A hull box beyond admission is refused. Checkpoint and replay across contact are identical. Review r4's spin witness is stopped. A corner keeps clear of both surfaces. A 298° turn through a wall stops short of it. Review r3's near-parallel start, from rest, holds with zero velocities through two ticks of a demand that moves it without the triangle. The zero-velocity fallback, the parallel versus near-parallel crosses, and the far-side overflow are covered. Review witnesses (`hull::witnesses`): review r5's yaw fixture keeps its start pose with zero velocities (commit check); the exit from x = 1 mm passes shallow to clear without holding; a crossing from a gap beyond 2⁴¹ mm travels to within 1/64 of the way and stops at least C short; review r6's box one s-unit through its plane commits a motion along the plane in full and stops one into it, both within f_T − Q; an obtuse floor-and-ceiling corner falls back when the ordered projection restores an inward component, and moves along the crease; a partial commit truncated inward (k ≡ 10 mod 11) falls back where the aligned one (k ≡ 0) commits; an edge contact removes the velocity into the edge (the plane normal would keep it). The environment binding round-trips through the frame row up to `u32::MAX`; a checkpoint is refused under another binding; `uc_create` and `uc_create_with_pack` of the toy bundle give identical checkpoints. |
| Corpus | **Re-baselined and reviewed.** The toy content gains frame 1, carrying the platform environment, so ship frames start at 2 and the `frames` case's same-tick frame id is 5. New cases, each checked by hand: `contact` (a ship lands from 3 m at speed, rests 5 mm above the deck, then slides along it at 300 mm/s while pressing in; a second ship settles on the shutter's top edge with zero velocity), `contact-turn` (a turn beside the closed shutter stops before the corner reaches it), and `contact-overlap` (a ship straddling the shutter refuses to move in, moves along, then out). |
| Determinism | **Pass.** `scripts/check_determinism.ps1` (`out/review/f4b-determinism.txt`, source `6076076`): Windows equals Arch on every line, `PASS 20 cases 467 ticks`, the three contact cases included. Rerun after review r2 (`out/review/f4b-determinism-2.txt`, source `f966372`): `PASS 20 cases 467 ticks`, exit 0. |
| Cost (release, Windows) | One ship with contact on the platform pack: **2.8 µs** per tick, stage 1 included. 1,000 ships without contact: 0.30 µs mean, 0.32 µs p99 per entity-tick (unchanged). A broad phase within an environment is F7's. |
| Game | **Pass.** `game/scripts/build_ucsim.ps1`, then `UnrealCitizenEditor Win64 Development`. `sim-tests.ps1 -Runs 2` (`out/f4b/tests-2`, source `6076076`): 42 tests per run, both green, 39 sessions opened and closed. `sim-corpus.ps1` (`out/f4b/corpus-2`): the corpus through `ucsim.dll` in the running game equals `uc-bot` on all 469 lines, zero differences; the negative control names `case=thrust tick=2 entity=2 field=vel_mm_s`. The first run (`out/f4b/tests-1`) found `UnrealCitizen.Sim.Frames` and `.Corpus` expecting F4 PR 1's counts; they are now two starting frames and twenty cases. |

**Code review:**

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f4b-pr2-terra.md`) | 4 | Fixed: the environment binding is canonical state (the content frame row's owner field); the review witnesses; the normal guarantee amended; determinism run |
| 2 | Astra (`out/review/f4b-pr2-astra2.md`) | 3 | Fixed: content frames derived from the bundle (one identity, one binding, whichever create); the owner codec up to `u32::MAX`; the witnesses strengthened (sustained-demand hold, exact one-s-unit overlap with both motions, a far start beyond 2⁴¹ mm with progress, ordered-projection and partial-commit fallbacks, edge response); the block-response rule and the normal guarantee restated |
| 3 | Astra (`out/review/f4b-pr2-astra3.md`) | 2 | Fixed: the near-parallel witness starts at rest and holds for two ticks of demand while the control moves; the record's placeholders filled. **Merge** |

## Decisions taken in implementation

- **Registrar transitions are system commands.** The host queues each FlightControl transition in the admission-ordered
  queue, outside the caller capacity, one per ship, after the commands admitted before it was seen; it has no lane and
  no receipt, only its event (actor zero). When a ship is destroyed, the host reads the lease's epoch in the same
  locked registrar step that advances to that tick, and the id's later incarnations adopt only newer transitions.
- **Bound sessions accept commands.** N5 refused `uc_submit` in a session bound to a registrar; the brief's trusted-input
  rules assume they accept it. They now do, with `UC_PILOT` from callers and the world's test-seat commands refused.
  Bound sessions still neither checkpoint nor run the corpus, so the host's own pilot transitions never enter a
  checkpoint.
- **The body-rate term uses `ω_s` directly.** WP-F4 §2 writes `ω' = ω + Q⁻¹ R_s⁻¹ Ω_s`; `R_s⁻¹ Ω_s` is `ω_s` exactly, so
  the rules use it and avoid two roundings.
- **The actuation summary is canonical state.** Each ship keeps its last summary in the registry encoding, so a
  restored session publishes the same summary as an uninterrupted one.
- **`uc-bot`'s PASS line counts what every runner replays.** The substitute model's lines are printed and compared
  across targets, but the game's library runs the reference model only, so `sim-corpus.ps1` skips them.
