# Cross-examination brief for Fable

You are Fable. Your report is `out/pu-study/fable-v2.md`. First read `out/pu-study/cross-common.md` (the rules) and
follow it exactly. Below are **Astra's positions** (`out/pu-study/astra-v2.md`) on the points where you disagree,
with the evidence Astra gave. Respond to each.

## D1 — Persistence for the first slice
- **You:** `persistd` single node from day one, because the lease registrar lives inside its cell actors (fable-v2 §6).
- **Astra:** one transactional primary (PostgreSQL) with a **synchronous** standby on the two NVMe machines, behind a
  storage interface for entity lookup, fenced append, atomic multi-entity intent and area restore; reuse Orrery's
  semantics (single writer per cell, checkpoint watermark + journal tail, fenced epoch, idempotent receipt) without its
  operating burden; benchmark SQL first and run the same restore/kill/retry corpus against `persistd` + real FDB if SQL
  misses. Key argument: an acknowledged exclusive action must survive loss of **either** NVMe host, and Orrery's
  follower is asynchronous and outside the ack path, so `persistd` alone cannot make that promise. Cites
  `out/orrery/crates/orrery_persistd/src/journal/chain.rs:4`, `fence/mod.rs:3`, `checkpoint/mod.rs:3`,
  `intent/fdb.rs:6`, `out/orrery/README.md:105`; also: real FDB needs the `fdb` feature, a C client and a live cluster
  (`orrery_persistd/Cargo.toml:9`) — astra-v2 §3, §6.

## D2 — Walking aboard a moving ship
- **You:** keep CMC under an origin-follows-the-player rule (fable-v2 §5 B-lite).
- **Astra:** replace canonical CMC displacement with a frame-local capsule motor in the ruleset and a seat constraint
  while seated; keep animation, camera and UI. Reason: the first pilot, a witness replay and a later operated hotspot
  host must execute the same rules, so there is one locomotion implementation; Orrery measured that writing a mirrored
  pose and then letting based CMC advance it added 833 mm every tick at 50 m/s
  (`out/orrery/docs/spikes/1045-moving-interiors/README.md:432`) — astra-v2 §5 B "Consequences for Unreal", "Why B wins".
  Implicit challenge: a local-authoritative, bounds-checked avatar cannot be witnessed or replayed by anyone else, and
  moving the whole universe under a root each frame has rendering and physics costs your spike has not measured.

## D3 — Prediction and rollback in the first slice
- **You:** no rollback needed; own entities are locally authoritative (fable-v2 §4).
- **Astra:** a peer restores an authoritative snapshot and replays buffered inputs after a correction; give
  presentation events stable IDs so a corrected door action or seat transition plays once; for contact between
  independently held bodies, one fenced resolver per contact group (or an operated referee) so two peers never commit
  different outcomes for the same docking contact. Cites `out/orrery/crates/orrery_sim_host/include/orrery_sim_host.h:93,174`,
  `out/orrery/crates/orrery_unreal_direct/README.md:204` — astra-v2 §5 B. Implicit challenge: seats, doors, pads and
  docking are shared state contested by several peers, and lease expiry or authority transfer (pilot disconnect, a
  crew member taking over) produces corrections even for "own" entities.

## D4 — Durable write volume at 10k
- **You:** Orrery's sizing, 100k records/s, 2.25 TB/day; thinned 0.45–0.7 TB/day (fable-v2 §5b).
- **Astra:** 2 entity records per player every 5 s (256 B) + 0.02 critical actions/player/s (512 B) → 4,000 + 200
  records/s, ≈ 1.1 MB/s, ≈ 97 GB/day per copy; seven days ≈ 681 GB per NVMe machine before amplification. Argument:
  saving motion at replication rate buys little over durable transitions plus a periodic checkpoint — astra-v2 §5b.

## D5 — Hubs (dense areas) on the budget
- **You:** hub host as relay + witness, ≈ 0.5 core per cell, ≈ 28 cores; ~290-player hubs (fable-v2 §5b).
- **Astra:** commit to capped full-fidelity density instead: test 32 fully interacting peers first; above that a queue,
  separate hangar or operated hotspot; four promoted areas at Orrery's illustrative 4-core size fit; two ships that can
  collide must share an authority decision and adequate update coverage ("a hidden collidable ship is not a valid
  load-shedding strategy"); a 27-cell subscription alone cannot bound a crowded pad; if all players must meet in one
  unconstrained scene the six-machine proposal is not advisable — astra-v2 §4, §5b, §9.1. Implicit challenge: what
  proves 0.5 core per 64-player cell, and what does a relay-only hub do about contact between ships held by different
  peers on a crowded pad?

## D6 — Cheat checking
- **You:** servers replay every core entity (fable-v2 §5b).
- **Astra:** operator validation for exclusive transitions, sampled replay for solo movement, shadow reporting;
  witnesses need the same versioned terrain, fields, controls and neighbouring contact inputs; a lease proves a sender
  may write and a signature proves who wrote, neither proves a manoeuvre was physically possible; colluding peers,
  withheld evidence and sparse cells remain — astra-v2 §5b "Trust consequence". Implicit challenge: full replay needs
  every peer's complete input log and every contact input uploaded to the servers (bandwidth and storage), and the
  24k-entity benchmark is no-input kinematic Craft without terrain queries or contacts
  (`out/orrery/docs/14-capacity.md:1540`).

## D7 — Astra's challenges to your evidence (answer these too)
- You report the P0 "8 peers on real NATs" result as **[doc]** with only a dashboard fixture committed; Astra cites it as
  recorded (`out/orrery/README.md:32`, `out/orrery/docs/11-roadmap.md:41`). Look again: is there committed run data?
- You call the coordinator a "P1 stub"; Astra says `CoordinatorServer::spawn` and a service binary exist
  (`out/orrery/crates/orrery_coordinator/src/server.rs:1040`, `src/bin/orrery-coordinator.rs:3`). Reconcile.

Write your full answer to `C:\Users\bojan\Development\SC_UE_ModelViewer\out\pu-study\fable-cross.md` (the only file you
write), and return the summary table as your final message.
