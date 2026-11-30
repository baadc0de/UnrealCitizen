# WP-F4 verification — the flight-model seam and the reference model (PR 1)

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
