# Cross-examination: Fable's answers to Astra

Fable, 2026-11-29. Read-only; nothing built. `O:` = `out/orrery`, `U:` = UnrealCitizen root.
Marks: **[verified]** I opened the file in this round and it says this; **[measured]** a committed result or
measurement table; **[inferred]** my reasoning or arithmetic (assumptions stated). **[doc]** = stated in Orrery's
documents with no committed data behind it.

Result in one line: I change two positions (D4, D6), revise four (D1, D2, D3, D5), and on D7 keep one half and
change the other.

---

## D1 — Persistence for the first slice

**Verdict: revise.** Keep `persistd` as the authority arbiter. Concede Astra's durability requirement, and meet it
with the durable tier `persistd` already uses for exclusive state (FoundationDB with redundancy across the two NVMe
hosts), or with a PostgreSQL implementation of `persistd`'s existing store traits. Not with the chain follower, and
not with a new arbiter written on SQL.

**Proof.**

- The lease registrar is part of the cell actor: "In-memory lease registrar state machine (D7). A cell actor owns
  one instance in the integrated runtime." `O:crates/orrery_persistd/src/lease.rs:1-3` **[verified]**. Also
  `O:docs/00-overview.md` §4.2: the registrar "physically executes inside each cell actor's single-writer event
  loop" **[verified]**. So a different store under a *different* service means writing a second arbiter. That part
  of my report stands.
- Astra is right that the journal follower cannot carry a synchronous promise: "Replication is **async**: it is not
  in the ack path" `O:crates/orrery_persistd/src/journal/chain.rs:6-7` **[verified]**; RPO "≤ ~100 ms"
  `O:crates/orrery_persistd/Cargo.toml:18` **[verified]**.
- But the follower is not where `persistd` keeps exclusive state. Leases, fences, checkpoints and intents go to FDB:
  - `persistd` refuses to run as an authority without it: "authority requires --fdb-cluster-file; use
    --allow-volatile-leases only for local development or tests" `O:crates/orrery_persistd/src/bin/persistd.rs:1062-1064`
    **[verified]**.
  - Lease rows: `FdbLeaseStore`, "FoundationDB-backed durable registrar rows"
    `O:crates/orrery_persistd/src/lease/fdb.rs:1` **[verified]**. Heartbeats do not write; claims do
    (`lease.rs:485-486` **[verified]**).
  - Intents: "one serializable `db.run` transaction" `O:crates/orrery_persistd/src/intent/fdb.rs:3` **[verified]**.
  - Orrery's own deployment: "FDB ×3, triple redundancy" `O:docs/09-services-and-ops.md:57,72,99` **[verified]**.
- So "an acknowledged exclusive action survives loss of either NVMe host" is a property of the FDB redundancy mode,
  which is replicated before commit **[inferred, general FDB behaviour; not in this repository]**. With two NVMe
  hosts that means `double` redundancy plus coordination processes on a third machine, the same shape as Astra's
  "third cheap machine can arbitrate leadership". Orrery specifies triple on three NVMe nodes; double on two is not
  Orrery's tested layout **[inferred]**.
- Astra's "storage interface for entity lookup, fenced append, atomic multi-entity intent and area restore" already
  exists in `persistd` as traits with in-memory and FDB implementations: `LeaseStore` (`lease.rs:136`),
  `FenceStore` (`fence/mod.rs:179`), `CheckpointStore` (`checkpoint/mod.rs:112`), `IntentExecutor`
  (`intent/mod.rs:2577`) **[verified]**. A PostgreSQL back end is a third implementation of these, about
  3,500 lines of FDB code today (`lease/fdb.rs` 251, `fence/fdb.rs` 307, `checkpoint/fdb.rs` 699, `intent/fdb.rs`
  2,285) **[verified by line count]**. One constraint: the checkpoint transaction must read the fence row in the
  same transaction (`fence/mod.rs:5-8` **[verified]**), so the four stores must share one database.

**What I concede.** My slice layout (fable-v2 §6: one `persistd`, one FDB process, follower off) loses acknowledged
exclusive actions if that machine's disk is lost. For a five-player slice I accepted that silently; it should have
been stated. I also wrote "intents off" for the slice while expecting seat and pad claims to be exclusive; those
need the lease path at least, which needs FDB or an equivalent store.

**Check of Astra's citations.**

| Citation | Says what Astra claims? |
|---|---|
| `journal/chain.rs:4` | Yes. Lines 4-8: one async follower, not in the ack path. |
| `fence/mod.rs:3` | Yes. Epoch fencing by CAS; zombie cannot commit a stale checkpoint. |
| `checkpoint/mod.rs:3` | Yes. Checkpoint = base plus journal watermark; restore replays the tail. |
| `intent/fdb.rs:6` | Yes. Idempotency row read first. |
| `README.md:105` | Partly. Line 105 is about journal growth and retention (D20 / D23), which supports the sentence on deleting old segments. It says nothing about the follower being asynchronous. |
| `orrery_persistd/Cargo.toml:9` | Content true, line off. Line 9 is a comment on the default journal; the `fdb` feature ("links the C client (`libfdb_c`). Tests that need a live cluster…") is lines 26-29. |

Astra's conclusion "`persistd` alone cannot make that promise" follows only if "alone" means "without FDB". The
cited files do not show that; `persistd.rs:1062` shows FDB is mandatory for authority.

**Deciding experiment.** On the two NVMe hosts: `persistd` + FDB `double`, coordination on a third box. Run Astra's
own gate 3 (two clients race for one bay and one ship) at 200 exclusive transitions/s and power off either NVMe host.
Pass: zero acknowledged transitions lost, service resumes within 30 s. If FDB fails this or its operation costs more
than a week to make routine, implement the four traits on PostgreSQL with a synchronous standby and rerun the same
test. Either way the registrar, gateway and cell actors are kept.

---

## D2 — Walking aboard a moving ship

**Verdict: revise.** Keep CMC under the origin-follows-the-player rule for the first slice, as a gated experiment
with numbers. Concede that this cannot be the long-term locomotion: witness replay, operated hosts and on-foot
combat all need a frame-local motor in the ruleset. The avatar's frame-local pose goes on the wire and into storage
in ruleset units from day one, so the motor can be swapped without a format change.

**Proof for keeping it in the slice.**

- Astra's number is real but measures a different configuration. `O:docs/spikes/1045-moving-interiors/README.md:432-441`
  **[verified]**: the 833 mm per tick is variant `cmc`, "with the mirror writing the ruleset's pose into the capsule
  before CMC ticks" and based movement on; "Based movement and a written pose double-count by construction". My
  proposal writes no pose into the capsule and has no moving base: the ship is stationary in the Unreal world.
  None of #1045's four variants (`cmc`, `cmc_nobase`, `cmc_drive`, `mirror`) tests that. So the citation neither
  refutes nor supports my proposal.
- The same section supports the premise that the moving frame is what breaks CMC, not walking itself: with based
  movement off, "Assertions come from the floor offset and from collision, never from the moving frame"
  (`README.md:453-454` **[verified]**), and the residual errors were a 24 mm floor offset and a fitting "the ruleset
  does not have (it has no collision at all)" (`:446-450` **[verified]**).
- The existing first-person code assumes a world-fixed ship in ways the rule preserves and a moving ship breaks
  **[verified]**: capsule axis is world Z (`U:plugins/SCBridge/Source/SCBridge/Private/SCFirstPersonCharacter.cpp:232`),
  fall recovery tests world Z against `RecoveryZ` and teleports to `LastSpawn` (`:262-264`), gravity is the world
  setting (`U:…/Private/SCViewerSubsystem.cpp:628`). 59 world-location reads in that module's `Private` folder
  **[verified by grep count]**.
- Astra's alternative has a cost her report does not size. A frame-local capsule motor in the ruleset needs
  deterministic capsule-versus-game-collision in Rust. Orrery does not have it: D53 lists "static-geometry hit test"
  as missing (`O:docs/adr/0053-unreal-client-host-scope.md:312` **[verified]**), and #1044 compared rays against a
  synthetic 256 m body (`O:docs/spikes/1044-one-body-cook/README.md:67-80` **[verified]**), not a capsule against
  ship interiors with animated doors, lifts and ladders. Neither report has evidence for how long that takes.

**What I concede.**

- A local-authoritative avatar cannot be replayed by a witness or a host. I said "bounds-checked only" (fable-v2
  §5b); Astra is right that this means two locomotion implementations if the motor comes later, and that the hub
  host in D5 cannot check walkers beyond invariants.
- "Moving the universe under a root" is unmeasured. I listed it as risk 6; it remains unproven **[inferred]**.
- #1045's own verdict is Astra's direction: "Variant (b) is what the slice should ship for nested avatars"
  (`README.md:491` **[verified]**).

**Neither side can prove it from the code.** Deciding experiment (my N3, with thresholds):

1. Ship as world origin, universe root moved each frame, player walks a corridor loop for 10 minutes while the ship
   flies 500 m/s with 5°/s roll, once in open space and once 200 m above terrain and past a station.
2. Pass, all of: 0 mm frame drift; existing door, lift, seat and ladder automation green without edits to their
   logic; game-thread cost of the root move ≤ 1 ms at p99; no visible Lumen or shadow instability in captured
   frames; a second client sees the walker within 50 mm of the sender's frame-local pose.
3. Fail on any: adopt Astra's position (frame-local motor in the ruleset, CMC removed for avatars).
4. Independently, before S2 (witnessing) or any on-foot combat: the motor moves into the ruleset. The slice must
   therefore already send avatar pose as `(GridId, integer mm, quantized orientation)`.

---

## D3 — Prediction and rollback in the first slice

**Verdict: revise.** No rollback *driver* in the first slice, but only under a rule I did not state: claims on
shared state are pessimistic (the client waits for the grant). Concede three things Astra asked for: stable ids on
presentation events, a state-install path for authority transfer, and a single resolver for contact between
separately held bodies before ship contact is in scope.

**Proof.**

- Orrery's lease model as written assumes rollback. "Peers claim **optimistically** — simulate immediately, roll
  the claim back only if the CAS loses" `O:docs/adr/0007-authority-and-leases.md:14` **[verified]**; "a loser told
  inside it absorbs its optimistic claim through the ordinary rollback path"
  `O:crates/orrery_persistd/src/lease.rs:39-40` **[verified]**. So my sentence "own entities are locally
  authoritative so the slice needs no rollback" was incomplete: taking leases as-is with optimistic claims does
  need it. Without a rollback driver the client must not simulate a contested claim before the grant.
- Astra's citations show the capability, not the need. `O:crates/orrery_sim_host/include/orrery_sim_host.h:93-97`
  is `orrery_host_submit_command`; `:174-180` is the restore contract ("stepping with the same inputs submitted
  after the snapshot reproduces the same state hashes") **[verified]**. `O:crates/orrery_unreal_direct/README.md:204`
  says replayed events are "counted, not solved … presentation must de-duplicate by `(source, tick)`"
  **[verified]**. All three say what Astra claims. None shows that a slice without ship contact has a case where a
  peer must replay.
- Cases in the slice, each without replay **[inferred]**:
  - Own ship, own avatar: no remote authority, nothing to correct.
  - Seat or door on a ship another peer holds: a command to the holder; the requester plays the animation when the
    new canonical target arrives. Cost: one round trip of latency on doors and seats.
  - Pilot disconnects: lease expires after 10 s (`lease.rs:25` **[verified]**); the new holder installs the last
    state (`orrery_host_install_state`, header `:99` onward **[verified]**). That is a snap, not a replay.
- Contact between two strongly owned ships has no single authority in Orrery either: weak authority spreads
  through contact islands, strong ownership is "not stealable" (`ADR 0007:11-12` **[verified]**). Astra's fenced
  contact-group resolver is a new design in neither codebase, and it is the right one **[inferred]**. My report put
  ship-versus-ship contact out of the slice; I keep that, and add that the lease model must reserve a contact-group
  claim now so it is not a retrofit.

**What I change.** Event ids keyed `(source entity, tick, sequence)` are required in the slice, because state
install and late join replay door and seat events too. The #1052 ring (272 lines of C, `README.md:206`
**[verified]**) is cheap enough that "leave" in my reuse map should read "port in the step that adds contact".

**Deciding measurement.** In N9, record claim-to-grant time for seat and door commands across four real networks.
If p95 ≤ 150 ms (Orrery's rollback window, `lease.rs:38` **[verified]**), pessimistic claims stand and no driver is
needed until contact. If p95 > 250 ms, port the rollback ring before slice acceptance.

---

## D4 — Durable write volume at 10k

**Verdict: change to Astra's position**, with two terms added that her figure omits.

**Proof.**

- Astra's arithmetic is correct **[inferred, checked]**: 10,000 × 2 ÷ 5 s = 4,000 records/s × 256 B = 1.024 MB/s;
  10,000 × 0.02 × 512 B = 0.102 MB/s; sum 1.126 MB/s × 86,400 s = 97.3 GB/day; × 7 = 681 GB.
- My 2.25 TB/day is also correct arithmetic (100,000 × 260 B × 86,400 s), but its input is Orrery's assumption, not
  a requirement: "10 diff records/s per player", introduced as "game-dependent; stated so they can be re-derived"
  `O:docs/09-services-and-ops.md:317` **[verified]**. Nothing in `persistd` requires that rate. Lease heartbeats
  write nothing durable (`lease.rs:485-486` **[verified]**).
- What a 5 s checkpoint costs is a rollback of at most 5 s of motion after a crash. The lease already takes 10 s to
  expire before the entity is parked (`lease.rs:25` **[verified]**), so a faster uplink buys no faster recovery
  **[inferred]**. Live peers get motion from each other, not from the store.
- My own "thinned" figure (2–3 records/s per player, 0.45–0.7 TB/day) had no derivation. Astra's has one. Hers wins.

**Two additions.**

1. Evidence retention. Astra's §6 also keeps "enough signed inputs and frame/contact evidence to replay the accepted
   window". Orrery sizes the input log at "~20–30 kb/s per witness link" for 1–2 core entities
   (`O:docs/06-verifiable-core.md:410` **[doc]**); the 32-peer in-process swarm measured a witness lane of
   180–194 kb/s per peer over up to 7 links (`O:docs/11-roadmap.md:704` **[measured, in-process]**). If every
   player's log reached the servers and were kept: 10,000 × 25 kb/s = 31 MB/s = 2.7 TB/day **[inferred]**, 28× the
   state journal. So logs must be sampled or held in a short window (one hour of all logs ≈ 113 GB).
2. On-disk overhead. Orrery measured about 95 bytes of journal-plus-index growth per record before retention was
   fixed (`O:README.md:102-105` **[verified]**), which is 37 % on a 256 B record. Astra's "2× amplification" row
   covers it.

**Deciding measurement.** S4 as in my plan, but at 4,200 records/s with 10× bursts, and report bytes on disk per
logical byte over 24 h.

---

## D5 — Hubs on the budget

**Verdict: revise.** Keep the relay-plus-witness hub host as the design for on-foot crowds. Adopt Astra's contact
rule (a hub host must be the single resolver for ships that can touch) and her fallback (an explicit cap with a
queue or separate hangar). Drop "~290-player hubs" as a planning figure until measured; plan to 32, then 128.

**Proof.**

- The 0.5 core is not proven. My report labelled it "Design target, unmeasured"; that is still its status. What I
  can give is arithmetic with stated assumptions **[inferred]**:
  - Forwarding, 64 players, 24 high-rate entities per viewer at 20 Hz: 64 × 24 × 20 = 30,720 entity updates/s out.
    At Astra's own figure of 3 µs per delivered update (astra-v2 §5b) that is 0.09 core.
  - Re-executing 128 core entities at 60 Hz at the measured kinematic cost, 15.465 ms ÷ 24,000 = 0.64 µs per
    entity-tick (`O:docs/14-capacity.md:1546` **[measured]**): 128 × 60 × 0.64 µs = 0.5 % of a core; 5 % of a core
    if a flight ruleset costs 10×.
  - Sum ≈ 0.15 core per 64-player cell under these assumptions. The measured input is a no-input workload (see D6),
    so this is an estimate, not evidence.
- Astra's alternative number is no better evidenced. Four cores per promoted area is Orrery's estimate for a
  component that does not exist (`O:README.md:38-40` **[verified]**; Astra says "Measure that size").
- Orrery's own promoted regime does not simulate players on the host: the field host "assumes cell-entity
  authority; peers keep authority over their own characters" `O:docs/00-overview.md:136` **[verified]**. A hub host
  that leaves avatars and ships with their owners is consistent with that.
- Astra's contact challenge stands and I have no answer in fable-v2. A relay-only host does nothing about two ships
  held by different peers touching on a pad, and Orrery has no rule for it either (D3). So the hub host must step
  the ships inside a contact group itself. Its cost depends on a deterministic ship-contact test that neither
  codebase has (fable-v2 §7; astra-v2 §7 "Canonical contact data"). Unmeasurable today.
- A 27-cell subscription does not bound a crowded pad: agreed. The bound is the 24-entity high-rate set
  (`O:crates/orrery_spatial/src/config.rs:44-45`, from my v2 survey, not reopened), which caps bandwidth but shows
  266 of 290 neighbours at 1–4 Hz. Whether that is acceptable is a product call, as Astra says.

**What I concede.** The owner decision Astra ranks first (how many must interact in one place) is the right framing.
My 35 % in 12 hubs of 290 was an invented distribution. Astra's "250 promotions at 40 per area" and my "55 cells ×
4 vCPU" reach the same conclusion: full simulation of dense areas does not fit six machines.

**Deciding experiment (S3, tightened).** Headless hub host with the UC ruleset and bot clients:
64 then 128 avatars on foot plus 8 ships parked and 2 manoeuvring on one pad. Record host CPU, egress, and client
frame time. Decision rule: ≤ 1 core and ≤ 35 Mbit/s per 64 players with contact resolved on the host → relay /
witness / contact-referee host is the design, and the cap per hub is whatever the 16 non-storage P-cores per box
carry. > 2 cores per 64 → Astra's capped design with at most four to eight promoted areas.

---

## D6 — Cheat checking

**Verdict: change to Astra's position.** Operator validation for exclusive transitions, sampled replay for solo
movement, shadow reporting. Full server replay becomes an option to adopt only if a measurement allows it.

**Proof.**

- My claim rested on one benchmark, and Astra's description of it is correct: "The workload is 100%
  `RegolithState::Craft`, no input and no emitted event" `O:docs/14-capacity.md:1394`; "not a recorded live
  gameplay trace … does no destination-side work" `:1470-1472` **[verified]**. Her cited line 1540 is the table
  header of the same run; the row is `:1546` (15.465 ms executor) and the next row gives 14.238 ms on the ECS
  back end, which is the figure she quotes **[verified]**. No terrain query, no contact, no input decoding. It
  bounds the bookkeeping cost, not a flight ruleset.
- Bandwidth and storage were understated in my report. I assumed 14 kb/s per player. Orrery's figure is 20–30 kb/s
  per link for 1–2 core entities (`O:docs/06-verifiable-core.md:410` **[doc]**), so every player's log to the
  servers is 200–300 Mbit/s, not 140 **[inferred]**; kept, it is 2.2–3.2 TB/day (D4).
- Replay needs the inputs a manoeuvre depended on. Terrain is available to a server (it is in the ruleset); the
  contact inputs from neighbouring bodies are not in any log format today: the `FrameChange` record is "still
  deferred" (`O:docs/spikes/1045-moving-interiors/README.md:425-426` **[verified]**). Astra's "witnesses need the
  same versioned terrain, fields, controls and neighbouring contact inputs" is correct.
- Astra's cited `O:docs/14-capacity.md:1540` therefore supports her challenge. Her positive proposal (sampling) has
  no measurement behind it either, but it needs none to be affordable.

**What survives of my position.** The budget arithmetic for full replay, as a threshold rather than a claim
**[inferred]**: 20,000 entities × 60 Hz = 1.2 M entity-ticks/s. Four cores allow 3.3 µs per entity-tick. The
measured no-input cost is 0.64 µs. Parked and in-quantum ships need no replay, so the live count is lower.

**Deciding measurement.** After N5, run the conformance corpus through the flight ruleset with real inputs, the
height query and gear contact, single core. If ≤ 3 µs per entity-tick at p99 and log upload ≤ 30 kb/s per player
measured, full replay of ships in flight fits four cores and ~300 Mbit/s and can replace sampling for the flight
core. Otherwise sampling stays.

---

## D7 — Astra's challenges to my evidence

### P0, "8 peers on real NATs"

**Verdict: keep [doc], and narrow it further.**

- `O:README.md:32` and `O:docs/11-roadmap.md:41` say what Astra quotes **[verified]**. Both are statements, with an
  issue number (#237) and no path to data. Grep for `#237` finds only these two lines **[verified]**.
- Committed data: `O:docs/data/` holds 37 result files; none is a P0 run (they are `p2-*`, `p5-*`, `ramp-*`,
  `direct-*`, `inproc-*`, `sidecar-ipc-*`, `extract-cost-*`, sweeps) **[verified by listing]**.
- The one P0 data file is `O:gates/p0-dashboard/testdata/soak.jsonl`, 35 lines, and its README calls it "a synthetic
  7-pair soak (6 direct, 1 forced-relay)" `O:gates/p0-dashboard/README.md:86` **[verified]**. In v2 I wrote
  "34-line"; `wc -l` gives 34 newlines, 35 records.
- New in this round: the committed lab is an emulated one. `O:gates/p0-nat-lab/deploy-gw.sh:2-14` **[verified]**:
  "Deploy a fake-NAT gateway for the P0 NAT lab … iptables NAT that emulates a chosen NAT type" (full cone,
  port-restricted, symmetric, UDP-blocked) over network namespaces; `nodes.sh:4-13` lists a host and eight peers
  behind four such gateways. Whether the criterion run used this lab or people's home connections cannot be told
  from the repository. "Recorded" is accurate for the claim; "committed run data" does not exist.

### Coordinator, "P1 stub"

**Verdict: change.** Astra is right; my label was taken from a stale header.

- `O:crates/orrery_coordinator/src/lib.rs:1` says "(P1 stub)" and `:16-19` says the wire server "lands with the full
  coordinator" **[verified]**. That header is out of date.
- `O:crates/orrery_coordinator/src/server.rs:1-3`: "The coordinator service … This is the process that was
  missing"; `pub struct CoordinatorServer` at `:1030`, `pub async fn spawn` at `:1040`, binding a real iroh
  endpoint **[verified]**. `O:crates/orrery_coordinator/src/bin/orrery-coordinator.rs:1-10` is a service binary
  with token authentication and a readiness line **[verified]**. Both citations say what Astra claims.
- What stays true from my report: state is in memory and the durable part is unbuilt: "the `fdb-state` feature's
  journaled epochs and island generation counters are not implemented" `lib.rs:10-12` **[verified]**. In the binary
  `fdb-state` only reads the strikes posture (`orrery-coordinator.rs:23-40` **[verified]**).
- Corrected wording for fable-v2 §3.2 and §4: "running service with in-memory state; restart loses islands and
  witness epochs until peers re-report; durable state not implemented". Reuse decision changes from "take, adapt
  (stub)" to "take as-is for the slice; add durability at S5". Effort drops from M to S for the slice.

---

## Summary

| Point | Verdict | One-line reason |
|---|---|---|
| D1 Persistence | **Revise** | Registrar lives in the cell actor (`lease.rs:1-3`), so keep `persistd`; Astra's host-loss requirement is valid but is met by the FDB tier `persistd` already mandates (`persistd.rs:1062`), or by PostgreSQL behind its four existing store traits. The async follower was never that path. |
| D2 Walking aboard | **Revise** | Astra's 833 mm figure is a pose-written, based-movement variant, not my configuration; neither side is proven. Keep CMC for the slice behind a gated test with thresholds; concede the motor must move into the ruleset before witnessing or on-foot combat. |
| D3 Rollback | **Revise** | Astra's citations show the ABI can roll back, not that the slice must. But Orrery's leases assume optimistic claims with rollback (`ADR 0007:14`), so the slice needs pessimistic claims, stable event ids and state install; contact needs one resolver, as Astra says. |
| D4 Write volume | **Change** | Orrery's 10 records/s is a stated assumption, not a requirement; Astra's 97 GB/day arithmetic checks out and mine had no derivation. Add input-log retention (up to 2.7 TB/day if kept) as a separate term. |
| D5 Hubs | **Revise** | 0.5 core per cell is unmeasured (arithmetic gives ~0.15 under stated assumptions); Astra's 4-core figure is equally unmeasured. Adopt her contact-referee rule and explicit cap as fallback; drop 290-player hubs as a planning number. |
| D6 Cheat checking | **Change** | The 24k benchmark is no-input kinematic Craft (`14-capacity.md:1394`), and log upload is 200–300 Mbit/s, not 140. Sampled replay plus operator validation by default; full replay only if the flight ruleset measures ≤ 3 µs per entity-tick. |
| D7a P0 real NATs | **Keep** | No run data committed; the only P0 data file is labelled synthetic, and the committed lab emulates NATs with iptables (`deploy-gw.sh:2-14`). |
| D7b Coordinator | **Change** | `CoordinatorServer::spawn` (`server.rs:1040`) and a service binary exist; "stub" came from a stale header. Still true: in-memory state, durability not implemented (`lib.rs:10-12`). |
