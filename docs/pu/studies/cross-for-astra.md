# Cross-examination brief for Astra

You are Astra. Your report is `out/pu-study/astra-v2.md`. First read `out/pu-study/cross-common.md` (the rules) and
follow it exactly. Below are **Fable's positions** (`out/pu-study/fable-v2.md`) on the points where you disagree,
with the evidence Fable gave. Respond to each.

## D1 — Persistence for the first slice
- **You:** PostgreSQL primary + synchronous standby on the two NVMe boxes behind a storage interface; benchmark
  `persistd` + FDB later and adopt it only if SQL misses (astra-v2 §6).
- **Fable:** `persistd` single node from day one. Reason: Orrery's lease registrar runs inside `persistd`'s cell
  actors, so authority arbitration and persistence are one component; a different store means a different authority
  arbiter, which is exactly the piece the trajectory does not allow to be replaced later, turning the path into a
  pivot. Cites `out/orrery/crates/orrery_persistd/src/lease.rs` ("A cell actor owns one instance in the integrated
  runtime"), `lease.rs:25` (10 s TTL), `keyspace.rs:22-37` (keys already carry the grid id), `Cargo.toml:12,29`
  (FDB optional), `src/bin/persistd.rs:156-159` (volatile lease store without FDB) — fable-v2 §6, §4.

## D2 — Walking aboard a moving ship
- **You:** canonical frame-local capsule motor in the Rust ruleset replaces CMC displacement; keep animation, camera,
  UI (astra-v2 §5 B, "Consequences for Unreal").
- **Fable:** keep CMC as a "local-authoritative presentation" tier (bounds-checked only) by making the local player's
  current frame the Unreal world origin: the ship the player stands in is fixed in the Unreal world and the rest of
  the universe is attached under a moving root, so CMC, collision, lift, ladder and seat code run unchanged because
  for them the ship never moves. Avoids the #1045 failure. Marked unproven; needs a spike (Lumen, terrain, distance
  fields). Must move into the core before on-foot combat — fable-v2 §5 B-lite, §9 risk 6.

## D3 — Prediction and rollback in the first slice
- **You:** the pilot restores an authoritative snapshot and replays buffered inputs after a correction; contact
  groups get one fenced resolver (astra-v2 §5 B).
- **Fable:** not needed in the slice: a peer's own entities are locally authoritative, so there is no remote
  authority to disagree with; remote entities are interpolated from 20 Hz snapshots. Orrery's C rollback driver
  (`orrery_unreal_direct`) is left for later collisions and combat — fable-v2 §4 row "Spike #1052", §5.

## D4 — Durable write volume at 10k
- **You:** 2 × 256 B records per player every 5 s + 0.02 critical actions/player/s → ~4,200 records/s, ~97 GB/day
  per copy (astra-v2 §5b).
- **Fable:** Orrery's sizing of 4 hot entities per player and 10 diff records/s per player at ~260 B → 100k records/s,
  26 MB/s, 2.25 TB/day; under a day of retention on assumed 1.92 TB mirrored drives; can be thinned to 2–3
  records/s per player (parked/landed ships emit nothing, quantum one record per leg) → 0.45–0.7 TB/day. Cites
  `out/orrery/docs/09-services-and-ops.md:317` — fable-v2 §5b.

## D5 — Hubs (dense areas) on the budget
- **You:** cap full-fidelity local density; queues, instanced hangars, or a small pool of operated hotspots; four
  promoted areas fit; 250 promotions cannot (astra-v2 §5b, §9.1).
- **Fable:** hub host as **relay + witness**, not simulator: players keep authority over their own avatars and ships;
  the host filters, forwards and spot-checks; ≈ 0.5 core per hot cell → ≈ 28 cores for 55 cells, vs ≈ 220 cores if
  hubs are simulated at 60 Hz (55 × 4 vCPU, `out/orrery/docs/09-services-and-ops.md:168`). Supports ~290-player hubs
  if the target holds; the target is unmeasured — fable-v2 §5b.

## D6 — Cheat checking
- **You:** operator validation for exclusive transitions, sampled replay for solo movement, shadow reporting; witnesses
  cannot be manufactured in empty space (astra-v2 §5b "Trust consequence", §9.4).
- **Fable:** the servers could replay **every** core entity: Orrery measured 24,000 kinematic entities stepping in
  ~15.5 ms on one core (`out/orrery/docs/14-capacity.md:1548-1554`), so replaying all ~20k core entities at 60 Hz costs
  ~1 core at Skirmish cost, 4–5 if a flight ruleset costs 5×; this removes the dependency on honest neighbours for
  the flight core. Unmeasured for a flight ruleset — fable-v2 §5b "Trust and cheating consequences", CPU table.

## D7 — Fable's challenges to your evidence (answer these too)
- Fable reads the P0 "8 peers on real NATs" result as **[doc]**: "I found only a 34-line dashboard fixture committed,
  not the run data" (fable-v2 §3.4). You cite it as a recorded result. Which is right?
- Fable reads the coordinator as a self-labelled "P1 stub" with in-memory state (`orrery_coordinator/src/lib.rs:1-19`);
  you say the wire server exists (`server.rs:1040`). Reconcile.

Write your full answer as your final message (it is saved as `out/pu-study/astra-cross.md`).
