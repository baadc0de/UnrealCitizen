# WP-F9 — Presentation and input

Phase 1, wave 2 start, wave 3 finish (`docs/work-packages/WP-F0-phase1-plan.md`, row F9). F1 gave the registry, the
create command and its receipt contract; F4 pilot authority, `UC_DEMAND` and the actuation summary; F5 spinning body
frames and frame crossings; F6 `UC_QUANTUM` and the `UcQuantum` array; F10 the multi-environment scenario, its record
and its merged bundle. F9 joins them to the game:
- **the game's session loads the scenario bundle**, and there is one live session per game instance, bound to the
  registrar (§2);
- **placed ships get their identity by `Create` under a requested id**, with registrar resources owned by the
  session's incarnation of the ship, so a re-created ship never inherits the grants or door state of the destroyed one
  (WP-N5's open item; the requirements of `WP-F1-entity-registry.md` §6) (§3, §4);
- **flight and quantum input become commands** (`UC_DEMAND`, `UC_QUANTUM`, and the pad and door orders of F7) (§14);
- **publications drive the ship's transform, its thruster effects (WP-M4) and the HUD**, interpolated from the 60 Hz
  ticks to the render rate (§15, §17);
- **Unreal's world origin follows the player's frame**, across frames and bodies, and the scenario's environments and
  terrain are placed at their world frames (§16);
- **nothing flows back into simulation state** (`docs/04-persistent-universe.md` §3), enforced at one submission path
  with typed provenance and tested with negative controls (§5, §18);
- the **measurements** F0 asks for (bridge cost, frame time against the N4 control) and **the owner's flight-feel
  assessment at 60 Hz**, recorded with the register's 60 Hz row (§19, §20).

**Acceptance (F0, row F9).** "The trip flyable in PIE; game-thread bridge cost ≤ 1 ms p99; frame time recorded against
the N4 control; **flight feel at 60 Hz** assessed by the owner on the Golem and the Gladius (hover, slow docking, boost,
a hard turn), with the 60 Hz disposition updated in §4; ship identity: a real-pack Golem placed with an identity and
its seat claimed through the registrar, a failed placement, a denied destroy and its retry, a lost receipt (an
`APPLIED`, and a `DENIED` for a requested id already live), and re-creation while a seat and a door are held with
delayed old-incarnation operations (F1 brief §6)." The identity items are Part A's (§9); the rest is Part B's (§21).

**Sources.**
- The briefs: WP-F0 (row F9, the seam's actuation summary, the waves), WP-F1 (§1 registry operations, §2 admission and
  execution, §3 the wire widths, the output-prefix rule, receipts and recovery, §6 the requirements moved to F9), WP-F2
  (§3 port assignment), WP-F3 (§6 content frames and the reframe error), WP-F4 (§1 the seam and capabilities, §2
  rounding rows 5 and 9, §3 pilot and demand: "the game sends a demand every frame with a short hold (§4 of F9)", here
  §14.1), WP-F5 (§2.4 the body-link reframe error, §2.5 crossings, §2.6 spinning frames), WP-F6 (§4 orders and
  refusals, §8.1 `UcQuantum`, §17 the presentation it leaves to F9), WP-F10 (§3 the record, §6 `level_from_authored`, §7
  the terrain level, §9 "F9's"), WP-N1 (the session and tick hooks, the Scheduling gate's 1 ms), WP-N4 (the frozen-pose
  control), WP-N5 (the arbiter, keys and integrations), WP-M4 (thruster bindings).
- **In flight on other branches** (read with `git show`): WP-F8 on `wp/F8-capsule` (Part B: §15.2 the interfaces it
  reserves, §16 B1, B3, B4 and B5, which need F9; §18 the Phase 2 follow-up "walking across sessions"); WP-F7 on
  `wp/F7-landing` (Deliverables: the numbering and capability rules, and its Part A / Part B split, which this brief
  follows; §3.1 content resource ids, §7 the Pad grant and `UC_PAD_SPAWN`, §8 hangar doors, §9 `UcLanding`, `UcPad`,
  `UcFrameAperture`, §12.5 the route witness, §14 the contact gate's PIE half, §21 "a requirement on F9", §23 B-2 the
  replay of system commands).
- The code at `0616667` (§1).

**Provenance in this brief.** As in F5–F8: **Sourced** when a value comes from data or from an adopted register row,
cited; **Declared** when F9 chose it, with the reason, a register row and its trigger and consequence. F9 adds **no
canonical rule**: every new value is presentation, input mapping, identity bookkeeping, registrar ownership or a
measurement procedure. Nothing here is a Star Citizen game value; where a value sizes something the player sees or
feels, it is F9's own and the owner may change it (§24).

## How this brief is organised: Part A and Part B (restructured in round 3)

After three rounds over four coupled PRs, the coordinator split the brief as WP-F7 and WP-F8 were split (review r3):
- **Part A, designed for implementation: PR 1.** The one bound session loading the bundle, ship identity, the registrar
  changes (incarnation handles, authority by attachment mode, the explicit strict open, retirement, detach, the
  process-lifetime registrar), the one submission path with typed provenance and session-epoch binding, the content
  queries and the ABI additions PR 1 needs. Sections §1–§12. Part A gets its own implement verdict and is implemented
  first.
- **Part B, a reserved design: PRs 2–4.** Placement on pads, input, presentation, origin following, the HUD, the
  host-recorded command log and `/sim/record` (moved from Part A in round 4, §18.1), presentation independence,
  measurement and the flight-feel session. Sections §13–§23. It stays as written, with the known open findings listed
  against it (§23) rather than resolved now, and it is re-reviewed when Part A has merged and after WP-F7 Part A and
  WP-F8 PR 2.

**F0's exit check, by part.**

| F0 exit item | Part A (PR 1) | Part B (PRs 2–4) |
| --- | --- | --- |
| A real-pack Golem placed with an identity, its seat claimed through the registrar | an RPC-created Golem (§3.6), registered, its pilot seat claimed, `UC_PILOT` applied | re-run on the pad-spawn path |
| A failed placement; a denied destroy and its retry; a lost receipt (`APPLIED`, and `DENIED` for a live id) | §3, §9 | re-run on the pad path |
| Re-creation while a seat and a door are held, with delayed old-incarnation operations | §4, §9 | re-run on the pad path |
| The trip flyable in PIE | — | PR 4 |
| Bridge cost ≤ 1 ms p99; frame time against the N4 control | — | PR 4 |
| Flight feel at 60 Hz, the disposition in §4 | — | PR 4 |

## Deliverables, in order

Each PR builds, has its own exit, advertises only what it completes and needs no later PR's code.

**Part A — designed for implementation.** PR 1 lands in three parts (the owner, 2026-12-29), each reviewed for itself:
- **1a, the rules core:** §4, §7 and the corpus of §9 in `uc-rules`, `ucsim`, `uc-conformance` and `uc-bot`. The game loads
  the library with the new functions and calls none of them yet: its sessions are legacy.
- **1b, the plugin's shared resources:** `SCBridge`'s keys, arbiter choice and strict rules for doors, lifts, seats and
  platforms (§5). They take effect only through queries that the application sets, and the game sets none yet.
- **1c, the game's session:** §2, §3, and §5's submission path, audit and RPC routes; it switches 1b's rules on.

1. **PR 1 — Session content, ship identity and the registrar.** One live session per game instance, bound to the
   process-lifetime registrar and created from the scenario's recorded bundle (§2); the identity ledger: requested ids
   reserved across producers, the three-class lane queue, per-kind receipt recovery, failing closed, teardown (§3);
   incarnation handles, authority by attachment mode, the explicit strict open, retirement, detach and the
   legacy-to-strict switch (§4); the one submission path, typed provenance, session-epoch and placement-token binding,
   the audit with the library's first-admission counts, per-resource arbiter choice, no presentation write-back or
   presentation-driven decision from strict attachments, negative controls on the real grant path
   (§5); the content queries (§7.2); RPC routes for ad hoc ships at canonical poses (§3.6). **The transitional policy**
   for ships Unreal still places (§3.7) holds until PR 2. **Exit:** §9. *Needs:* F1, F4, F5, F6, F10 (merged).
   World-less scenarios have no bundle until WP-F8 PR 1 and keep the legacy session.

**Part B — reserved design (§13–§23), re-reviewed before PR 2.**
2. **PR 2 — Placement, input, publication-driven presentation and the command log** (§13–§15, §18, with §18.1's log
   and `/sim/record`, the first PR that consumes them). *Needs:* PR 1, WP-F7 PR 2
   (`UC_PAD_SPAWN`, `UC_PAD_LEASE`, `UcPad`, `UcLanding`, content resource ids, `IN_PAD_VOLUME`), WP-F8 PR 2 (the
   migrated `phase1_route`).
3. **PR 3 — Origin following, environments at world frames, the HUD, the in-game route routes** (§16, §17). *Needs:* PR
   2; the bot comparison of the route needs WP-F7 Part B's witness and replay facility.
4. **PR 4 — Measurement, packaging check, the flight-feel session** (§19, §20). *Needs:* PR 3; for the whole trip,
   WP-F7 PR 2 and the owner's answer to WP-F6 §16.

**Numbering** (WP-F7's rule, Deliverables, applied to F9). F9 adds no pack section, command, event, registry encoding,
checkpoint or `RULES_VERSION`.
- **Capability bits are fixed now, whatever the merge order:** `UC_CAP_INCARNATION` = 2,097,152 (2²¹) and
  `UC_CAP_CONTENT` = 4,194,304 (2²²), advertised by PR 1; `UC_CAP_LOG` = 8,388,608 (2²³) is **reserved for Part B**
  (§18.1; advertised by the PR that adds the log, PR 2 as planned) and never advertised by PR 1. 65,536 is
  `UC_CAP_FP_MODE` (#105), 131,072 and 262,144 are WP-F8's, 524,288 is WP-F7's and 1,048,576 WP-F7's conditional second
  bit. PR 1 asserts at compile time that every bit of the merged mask, WP-F7's and WP-F8's are pairwise disjoint from
  F9's three (the reserved one included).
- **Registrar resource kinds** (the `kind` of `grant_submit` and `grant_read`, today `UC_SEAT` 1 … `UC_LIFT` 8) are
  allocated like commands, at the first PR that introduces them: F9 PR 1 plans **`UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10,
  `UC_SHIP_LIFT` 11**; if another package's kinds merge first, F9's take the next three, in this order. Flight control
  under a handle is internal to the registrar and has no caller-visible kind.
- **Function slots are allocated when the first PR that introduces them merges**, appended to `UcApi` in each package's
  stated order, and never move afterwards. **PR 1's seven slots** (§7) come in this order: `create_strict_with_pack`,
  `registrar_register`, `registrar_retire`, `admitted_counts`, `content_count`, `content_item`, `content_id`.
  **Part B's two** (`log_control`, `log_read`, §18.1) are not allocated by PR 1: they are appended, in that order, when
  the PR that adds the log merges, after whatever slot is last then (the same rule).

  | Merge order | PR 1's slots |
  | --- | --- |
  | F9 PR 1 before any other package adds a slot | immediately after `lane_receipt` (the last slot at `0616667`) |
  | another package's slots merge first (WP-F8 Part B plans a sample-read call, PR 3) | immediately after that package's last slot, in F9's order |

  F9's PR description and the contracts it amends state the final offsets.
- **Records.** PR 1's new records (`UcShipResource`, `UcContentItem`) start at their own v3.0 sizes; Part B's
  `UcLogEntry` gets its v3.0 size with its PR (§18.1). F9 grows no existing record.

## 1. What exists (from the code)

- **Two live sessions per game instance.** `UUCSimSubsystem` (`game/Source/UnrealCitizen/Private/Sim/UCSimSubsystem.cpp`,
  `Open`) creates an **unbound** live session on the toy content (`UCSim::ToyConfig(UC_LIVE)`), creates the toy bodies 1
  and 2 and ship 3 under requested ids, and runs the N1 Scheduling driver and the debug actor. `UUCGrantSubsystem`
  (`UCGrantSubsystem.cpp:152–168`) creates the process registrar and a **second**, registrar-bound live session on the
  same toy content for its actor (`1 + PIE instance`). Neither calls `uc_create_with_pack`. WP-F4's trusted pilot input
  (`UC_PILOT` from the registrar, `crates/ucsim/src/session.rs:45–78`) runs only in a bound session.
- **The registrar's lifetime is the game instances'.** The first `UUCGrantSubsystem` creates it; when the last one
  closes, it calls `registrar_destroy` and resets the per-actor request counters (`UCGrantSubsystem.cpp:231–237`). A new
  registrar starts every counter again.
- **Generations are per session.** Every session starts with an empty registry (WP-F1 §1) and tombstones live for the
  session, so a requested id created again in a new session is generation 1 again.
- **Pilot authority.** A pilot seat's claim grants `Resource::FlightControl(seat.ship)` (`crates/uc-rules/src/
  grants.rs:220–251`); the session reads `lease(FlightControl(id))` for each live ship and keeps a *pilot floor* per
  destroyed **ship id** (`session.rs:52–74`, `host.rs:67`); `Host::submit_pilot` coalesces queued transitions **by ship
  id**, dropping a new one whose epoch is not above the queued one's (`host.rs:293–299`). A seat claim is refused while
  the actor's pose names any seat (`grants.rs:232`). `Registrar::detach` stops the actor and leaves its held leases and
  pose as they are (`registrar.rs:250–257`). `Grants::release` (expiry calls it from `advance`), `Grants::renew` and
  `Grants::record` index `self.seats[&id]`. `UcSeatSpec` (`records.rs:606`) is `seat`, `ship`, `pilot`. The registrar
  keeps every admission and terminal for its lifetime (`registrar.rs:69`, `State::admitted`; WP-F8 B4 bounds it).
- **The legacy pose producer.** `UUCGrantSubsystem::SamplePose` (`UCGrantSubsystem.cpp:936–948`), on by default, samples
  `GetActorLocation()`, takes it through the vehicle's Unreal transform and sends the X in mm as `UC_POSE` / `UC_USE`
  (N5a's synthetic walking sample): an Unreal-derived value that mutates registrar state with no session command.
- **Other presentation write-backs (review r4).** A door order whose playback did not take the written value writes a
  **correction** to what the door shows (`IsDoorOpen` after playback, `SCShipLinkDoors.cpp:693–715`), and a held lift
  publishes its Unreal runtime's stop, target and queue with `Arbiter.Use` (`PublishHeldLifts`,
  `SCVehicleLifts.cpp:133–152`). Environments are `ASCVehicle`s too (`SCGrants::ShipId`: "an environment: its
  request"), so shared environment doors take the same path.
- **Lease rows on demand.** A `Door`, `Lift`, `Pad` or `Garage` claim or write of any nonzero id creates its lease row
  (`grants.rs:258–267`, `:290–303`): no catalog bounds them.
- **Pack creation takes a registrar already.** `uc_create_with_pack` (`lib.rs:437`) accepts `UcConfig.registrar` and
  `actor`, which are frozen for v3 (`records.rs:173`), so a v3 client can open a bound bundle session today.
- **The game's session generation.** `UUCSimSubsystem::Open` increments `SessionGeneration` (`UCSimSubsystem.cpp:115`)
  and drops what it tracked; deferred callbacks and the grant subsystem's work carry no such stamp.
- **The fence.** A subject command whose generation is live but whose frame or membership epoch changed is `STALE`
  (`crates/uc-rules/src/world.rs:599–607`); so is one naming a destroyed generation.
- **Game keys derive from the ship id alone.** `SCGrants::ShipId`, `SeatId`, `DoorId`, `LiftId` (`plugins/SCBridge/
  Source/SCBridge/Public/SCGrants.h:150–168`) hash `kind:key` strings with 64-bit FNV-1a. The scenario
  (`UCScenarioSubsystem.cpp:248`) and the Garage (`SCGarageSubsystem.cpp:709`) stamp `FleetShipId(owner, class)`, so their
  ships' seats, doors and lifts go to the shared arbiter today; two placements of one class would share an id
  (`phase1_route` on `main` has two C2 placements). Pads are keyed by environment request path and bay part (`PadId`).
- **Recovery exists for the toy creates only.** `UCSim::RecoverCreate` and `UUCSimSubsystem::Recover`, with a toy-only
  shortcut (generation one in a fresh session counts as applied).
- **Several submission paths.** The driver's frame batch, `UUCSimSubsystem::Submit` (`/sim/submit`) and the toy creates
  call `FUCSimSession::Submit`/`SubmitInOrder` directly. System commands (`UC_PILOT`) are queued by the host
  (`host.rs:293`) and appear in publications only as command events with `actor` and `request_id` 0 (`host.rs:338`),
  without their payload.
- **Close.** `FUCSimSession`'s destructor stops and destroys, and only logs failures; `Close` returns nothing.
- **The tick hook** calls the sim subsystem's and the grant subsystem's latch and sample one after the other, each timed
  only by itself (`UCSimGame.cpp:19–28`).
- **Every ucsim call goes through `UCSim::Call`** (`Public/Sim/UCSimFpMode.h`).
- **Content in the game.** No pack reader in the game and no ABI call that describes content.
- **On `main`, `phase1_route`'s pilot placement is a C2**; WP-F8 PR 2 migrates it to the Golem on Green Glade's pad. No
  scenario carries the Gladius. The prepared `phase1_route` bundle is 227 MB.

# Part A — designed for implementation (PR 1)

## 2. Session content: one bound session, loaded from the bundle

### 2.1 The registrar belongs to the process

- **Created once per process** by the game module (`UnrealCitizen`'s `StartupModule`, or the first game instance that
  needs it, under one process-wide guard) and **destroyed only at module shutdown**. No game instance destroys it, and
  the per-actor request counters live as long as it does. So handles (§4.1) and request ids are never reissued while the
  process lives. `-UCNoGrants`, `-UCNoSim` and commandlets create none, as today.
- Commandlets and the corpus runner create their own registrars, as N5b allows (several per process, each named by its
  token).

### 2.2 One session per game instance

- **The game instance owns one live session**, bound to the registrar, for its actor (`1 + PIE instance`).
  `UUCSimSubsystem` owns the handle; `UUCGrantSubsystem` keeps its arbiter and submits and reads grants through that one
  session. Only one session per actor is ever open: a replacement closes the old one first.
- **At game-instance start** the session opens bound on the built-in content: a **legacy session**, legacy attachment,
  N5's behaviour unchanged. N1's toy debug content and Scheduling driver run only under `-UCSimToy` and in their tests.
- **At scenario start**, once `FUCPrepared::Problem(Shallow)` has passed and before any ship is placed, the legacy
  session is replaced by one created from the record's bundle (§2.3): a **bundle session**, whose attachment is
  **strict** (§4). A scenario whose record has no bundle keeps the legacy session.
- **Close has a status.** `FUCSimSession::Close()` returns `{stop, destroy}` codes; `UUCSimSubsystem` keeps the last
  one (`/sim/state.close`). A close whose detach cleanup could not run (§4.5: a poisoned registrar) is `UC_POISONED`,
  and the grant subsystem then fails the instance closed (the denying arbiter, N5b) and opens no replacement.
- **Replacement invalidates what the old session issued.** Every request the arbiter had in flight is answered
  `bUnknown` (N5b's close path), and every handle id the game cached for the old session is dropped with its placements
  (§3.5). The old attachment's handles were retired by its detach (§4.5), so a stale id that still reaches the registrar
  is denied.
- `/sim/restart` is a replacement on the current scenario's content while that scenario runs. A scenario run that fails
  (its world lost, a load timeout, its session failed closed, its open refused) ends its bundle session with it
  (review r4 #1): the session closes, its placements' handles retired by the detach, and the instance returns to the
  legacy session; a restart after that opens the legacy session. A run on the legacy session (a record without a bundle,
  the `-UCSessionMode=Legacy` fixture) depends on that session too: it failing closed fails the run (review r5 #8). A replacement refused — on its arrival, or at once
  after the session it replaced has closed — fails the scenario that owns it (review r4 #2).
- **The session epoch** (review r4, finding 2). Every session the instance opens gets a **session epoch**: a
  process-wide `u64` counter (game side, never reused while the process lives; it replaces `SessionGeneration`'s
  per-subsystem count), assigned when its open is **started**, before any background work. Everything that can act on a
  session later carries the epoch it was made under: every `FUCLaneQueue` request, every deferred callback and timer of
  the identity ledger, teardown and the grant subsystem (destroy retries, "resubmit on a later publication", grant
  completions that lead to a submission), every **placement reference** handed to a caller (§3.6's routes return
  `{session_epoch, placement}`), and every background open (§2.3). **The check is at submission:** `FUCLaneQueue`
  submits a request only if its epoch equals the open session's, and the arbiter submits a grant request only under its
  own session's epoch; a mismatch is dropped before any ABI call, counted (`/sim/state.stale_session_drops`) and logged
  `UCSIM_STALE_SESSION` with both epochs. A placement reference of another epoch is refused by the routes (HTTP 409)
  and resolves to nothing in the ledger. So a delayed destroy or demand made for session `e` can never reach session
  `e + 1`'s `(X, 1)`, although that incarnation has the same generation, membership epoch and pilot epoch.
- **The one-session matrix** (finding 12; `game/scripts/rpc/sim-lifetime.ps1` updated by PR 1):

  | Switches | Registrar | Sessions per instance | Session |
  | --- | --- | --- | --- |
  | none | the process registrar | 1 | bound: legacy at start, strict from a bundle scenario |
  | `-UCNoGrants` | none | 1 | **unbound** (`registrar` and `actor` zero): the legacy built-in content, or a bundle scenario's bundle opened unbound through `uc_create_with_pack`; no attachment, so no registration, no handle, no `UC_PILOT`; ships get identity (create, destroy, recovery) and every grant is the immediate arbiter's, as today |
  | `-UCNoSim` | none | 0 | none; grants immediate, as today |
  | `-UCSimToy` | as without it | 1 | N1's toy content and Scheduling driver in that one session (legacy attachment when bound); the Scheduling gate (`game/scripts/rpc/sim-scheduling.ps1`) launches with `-UCSimToy` (PR 1 adds it to the script's arguments) |

  The lifetime driver's per-instance expectation becomes 1 session (2 `ucsim` workers) with and without `-UCNoGrants`,
  and it checks `/grants/state.open` false and the session unbound under `-UCNoGrants`.
- **A legacy fixture by switch** (finding 12): `-UCSessionMode=Legacy` (test configuration only) keeps the legacy
  session at scenario start even when the record has a bundle; the scenario's ships stay on the shared arbiter exactly as
  at `0616667`. N5's two-client scenario gate (`UCGrantPIETests.cpp:482`, the seat race on `c2_hangar`) runs with it on
  `c2_hangar`'s **valid prepared record as it is** — without a bundle before WP-F8 PR 1 (the switch is then a no-op),
  with one after — so it keeps racing one shared pilot seat whichever merges first; no test removes a bundle from a
  record (review r5, finding 9: after WP-F8 PR 1 that fails `FUCPrepared::Problem` before session selection, and stays a
  validation refusal where WP-F8 requires a bundle). Strict rules are tested on `phase1_route`, bundle-backed before and
  after WP-F8 (§9).

### 2.3 Loading the bundle

- **Which file.** The record's `bundle.pack`, never a derived name (WP-F10 §3). The config copies the negotiated
  table's `toy_config` (rules identity and seed), sets `mode = UC_LIVE`, `pack_digest` to the record's `bundle.digest`,
  `registrar` and `actor`, and opens through **`uc_create_strict_with_pack`** (§7.1), the explicit strict entry
  point; it never infers strict mode from a bound `uc_create_with_pack` (under `-UCNoGrants` the bundle is opened
  unbound through `uc_create_with_pack`, §2.2's matrix). Both refuse a digest mismatch and a bundle
  without a required section (`UC_INCOMPATIBLE`); the game refuses the scenario with the code and never falls back to
  the toy content.
- **Off the game thread.** The read and the open run on a background task through `UCSim::Call`; the handle is handed
  to the game thread when the task ends and used only there. The scenario stays in `Loading` meanwhile.
- **A background open is bound to its session epoch** (finding 2). The task carries the epoch assigned when it was
  started (§2.2). At most one open is in flight per instance. When it completes, the game thread adopts the handle only
  if that epoch is still the instance's pending open; otherwise (the scenario ended or was replaced while loading, a
  `/sim/restart` came in) the handle is **closed at once** — stop, destroy and its detach, status logged — and never
  used. Because the registrar attaches an actor once (`registrar.rs:140`), a replacement waits for the in-flight open
  to complete and be closed before starting its own open for the same actor; it never starts a second open beside it.
- **The seed** is `toy_config.seed` (Declared, §11); the session's open line logs the bundle digest, rules identity,
  seed and attachment.
- **Memory.** Private bytes with one and two PIE clients on `phase1_route` are reported.
- **Library features.** A bundle session needs `UC_CAP_INCARNATION` and `UC_CAP_CONTENT` advertised **and** a table
  `size` covering their slots (§7.5); otherwise the game refuses bundle scenarios ("library too old") and keeps legacy
  sessions. PR 1 does not need `UC_CAP_LOG` (Part B, §18.1).
- **Packaged builds** are Part B's (§23, item 17); PR 1 runs in the editor and in `-game`.

### 2.4 Content the game needs (§7.2's queries)

The game decodes no pack. At scenario start it asks the session once and keeps the answers:
- each **vehicle**: ordinal and section id; a placement's class resolves to its ordinal by that id, case-insensitively
  as WP-F10 compares classes, and must equal the record's `vehicles` index;
- each **environment section**: ordinal, id and the content frame that binds it, or **none**: `Content` admits an
  environment section that no world frame references (each referenced one is bound at most once,
  `content.rs:208–215`), so an unbound environment is a valid row with `frame` 0 (review r5, finding 10; §7.2);
- each **content frame**: parent, exact translation in s-units, static orientation, whether it spins;
- each **destination**: ordinal, frame, id and `on_parent_surface`;
- each **body**: frame, reference radius and atmosphere height;
- each **seat** (each pose of kind `Seat` in a vehicle section): its vehicle ordinal; its **`local`** = the pose's
  index in that vehicle's **complete pose array** (`pack.poses`, before any filtering by kind) — the index WP-F8's
  `interior` seat row stores in `Seat.pose` and `UC_SEATING` carries; and its full pose id `<instance id>/<attachment
  bone>` (`sim_pack.rs:303–309`). The pack writer puts the vehicle's own `Frame` pose at index 0 (`sim_pack.rs:341`),
  so the first seat's `local` is never 0, and other kinds may lie between seats. The query index enumerates seats
  vehicle by vehicle in vehicle ordinal order, then by `local`. **The content query reports no pilot flag** (review r4,
  finding 1): neither the pack nor WP-F8 PR 1's `interior::Seat` has one, so `UcContentItem` marks it unknown;
  registration takes it from the prepared seat role (§4.1);
- **pads** (kind 3) are Part B's (PR 2, with WP-F7's content resources); their record layout is fixed now (§7.2).

## 3. Ship identity

### 3.1 Requested ids, reserved across producers

- **The player's fleet ship** — the scenario's primary vehicle, which is the pilot placement in a scenario with
  placements — is `FleetShipId("you", class)`, and the Garage's fleet ships are `FleetShipId(owner, entity)`: these name
  fleet records.
- **Other scenario placements** are `SCGrants::Id("placement", "<scenario id>/<placement id>")`: stable and distinct for
  repeated classes.
- **Ad hoc ships** get a fresh id: 64 bits from the platform's cryptographic generator, never zero; a create `DENIED`
  because the id is live draws again, at most 4 draws (Declared, §11).
- **Reservation.** `FUCShipIdentity` reserves a requested id for exactly one placement, across every producer, from
  before its create is queued until the placement reaches `Gone` (§3.4's tables say when). A second placement asking
  for a reserved id is refused before anything is submitted.
- The incarnation `(id, generation)` is stamped on the actor (`ASCVehicle::GrantShipId` and a new
  `GrantShipGeneration`) only after the create's matched `APPLIED` receipt and the baseline check (§3.3). In a bundle
  session the identity ledger is the only stamping path for canonical ships.

### 3.2 The ledger and the three-class lane queue (amends WP-F1 §6)

`FUCShipIdentity` (`game/Source/UnrealCitizen/Private/Sim/UCShipIdentity.*`, game thread) holds each placement's state:
`Requested → Live → Leaving → Destroying → Retiring → Gone`, or `Requested → Failed → Gone`, with the lane, request ids, target
ticks and the incarnation once proven.

`FUCLaneQueue` is the game's **only** submission path into the session (§5). **A request's lane is read from the
command header it actually submits** — `header.entity` (WP-F1 §2), never from the producer or the ship the player is
acting on (review r4, finding 11). So a ship's create, destroy, demands and ship orders share the ship's lane (the ABI
has no second lane for a ship); WP-F7's `UC_ENV_DOOR` is on its **aperture's resource id** (WP-F7 §8), and WP-F8's
`UC_WALK` on its walker's id. The queue tracks the latest admitted target tick per lane and has three gameplay classes of
request, plus an ordered class for toy and test commands, chosen from the header's `kind` and, where the kind carries
both, its payload:
- **exclusive** — the identity requests `UC_CREATE`, `UC_PAD_SPAWN` (Part B) and `UC_DESTROY`. To admit one on lane `L`
  the queue (1) **closes `L`** to every producer, (2) targets the exclusive request **after the latest target tick of
  every command already admitted on `L`**, and (3) keeps `L` closed until the request's terminal receipt is matched.
  Every earlier command of `L` therefore executes before it, nothing after it until it is resolved, and
  `uc_lane_receipt(L)` returns its receipt whenever it is read after its target. Closing `L` holds only `L`: an
  aperture order or a walker's command on its own lane is not held by an exclusive request on a ship's lane;
- **reconciled** — orders, each with an outcome: `UC_QUANTUM`, `UC_REFRAME`, WP-F7's `UC_ENV_DOOR` and, from WP-F8,
  `UC_DOOR_ORDER`, `UC_LIFT_CALL` and **every `UC_WALK` whose `action` is nonzero** (`Place`, `MountLadder`: WP-F8
  §7.2, a one-shot action that a later sample must not supersede). They interleave with demands and with one another on
  their lane; their receipts are matched from publications, and one lost across a resync is reported "outcome unknown"
  and reconciled from the published state, never resubmitted blindly (WP-F8 §7.3's "otherwise reconciliation with
  current state");
- **latched** — `UC_DEMAND` and `UC_WALK` with `action` 0 (input only): each supersedes the previous one (WP-F4 §3);
  receipts counted, never recovered. A latched sample is never coalesced with, or dropped in favour of, an order.
- **ordered (toy and test)** (review r5, finding 3) — `UC_THRUST` (N1's Scheduling driver, `UCSimSubsystem.cpp:495`,
  and `/sim/submit`'s `thrust`) and the test-seat commands `UC_CLAIM` and `UC_RELEASE` (`/sim/submit`'s `claim` and
  `release`, `UCSimRpc.cpp:92`): submitted in order, **never coalesced** (a thrust adds velocity, so two thrusts on one
  lane are two increments), receipts matched like orders. `UC_THRUST` keeps its existing live expiry (`STALE` when
  expired at execution, `host.rs:342`). The test-seat commands are accepted by unbound sessions only: a bound session
  (legacy or strict) refuses them at admission (`UC_BAD_COMMAND`, `trusted_ok`, `host.rs:605`), and `/sim/submit`
  reports that disposition as it does today; under `-UCNoGrants` and in unbound toy runs they apply. The queue does not
  pre-refuse them, so the RPC dispositions stay as at `0616667`.

A kind the queue does not know is refused before submission (logged), so a command that a later package adds is
classified by that package's PR, never by default.

**Before admission** (finding 10). An exclusive request is `Pending` from the moment it closes its lane until the
library admits it; only an admitted request waits for a receipt. Each submission's per-command disposition
(`host.rs:637–660`) decides:

| Disposition | Then |
| --- | --- |
| `UC_ACCEPTED` | `Admitted`: receipt recovery (§3.4) starts; the lane stays closed |
| `UC_LATE` (the target sealed between the choice and the submit) | still `Pending`; the same ids are retargeted to `max(NextTargetTick(), the admission's tick + 1, the lane's latest admitted target + 1)` — still after every earlier command of `L` — and submitted again (a refused command raises no watermark, `UCSimSession.cpp:510–520`) |
| `UC_FULL` (the host's 128-command queue, or a new lane while the lane table is full) | still `Pending`, the lane closed; the same ids submitted again on a later frame, no receipt awaited |
| `UC_DUPLICATE`, `UC_BAD_COMMAND` | the queue's own ids or bytes are wrong: a broken invariant, failed closed (§3.4) |

**A create still `Pending` 600 ticks after its first submission** (Declared, §11) fails its placement: `Failed → Gone`,
nothing was created (it was never admitted), the reservation released, the refusal named (`UC_FULL` with the queue or
lane-table cause, or repeated `UC_LATE`). **A destroy still `Pending`** keeps trying on later frames — teardown must
complete, and nothing of it was admitted — reported each 600 ticks (`UCSIM_DESTROY_PENDING`) with its cause. A
`Pending` request is never taken as unknown: `UCSIM_IDENTITY_INVARIANT` applies only after `UC_ACCEPTED`.

**Amendment to WP-F1 §6** (recorded there by PR 1): "each lane has at most one outstanding request across all of the
game's producers" becomes "a request's lane is its header's entity; an **exclusive** identity request is the last
admitted command on its lane, targeted after every earlier one, and alone on the lane from its admission attempt until
its terminal is matched; orders (action-bearing walks included) are reconciled from state; input samples are latched".
The guarantee F1 needs — the create's and destroy's outcomes are always recoverable exactly — is kept.

### 3.3 Usable only after a matched `APPLIED`

**Ownership is proven only by a terminal receipt matched by `(lane, request_id)`** — from the publication, or, when lost,
from `uc_lane_receipt` — and a baseline that agrees. **The baseline alone is never proof** (WP-F1 §3). Until stamped,
the actor is a pending placement with no registrar resource.

### 3.4 Recovery, per kind

An **admitted** request's receipt (§3.2: only `UC_ACCEPTED` starts this) is read from the publication of its tick; if
the latch resyncs past it, from `uc_lane_receipt` (§3.2 guarantees it is that request's). `UC_BUSY` asks again next
frame. Every retry and resubmission below is a new queue request under the placement's session epoch (§2.2).

**Create** (and, in Part B, `UC_PAD_SPAWN`):

| Receipt | Baseline | Then |
| --- | --- | --- |
| `APPLIED (id, g)` | the incarnation live | stamp; register (§4.1); `Live` |
| `APPLIED (id, g)` | absent or another generation | broken invariant (only the game destroys its ships): fail closed |
| `DENIED` (requested id live, bad ordinal, limits) | — | `Failed`: nothing was created; the reservation is released at once (`Gone`) |

**Destroy** of `(id, g)`:

| Receipt | Baseline | Then |
| --- | --- | --- |
| `APPLIED` | `id` absent | `Retiring`: retire the handle (§4.4) — also when the tombstone publication itself was lost; on `UC_OK` release the reservation: `Gone`; on `UC_BUSY` stay `Retiring`, reservation and cleanup kept, and retry the (idempotent) retirement next frame, never resubmitting `UC_DESTROY`; any other code is terminal: fail closed (below) |
| `STALE` | `(id, g)` live (its frame or membership epoch moved, `world.rs:599`) | keep the reservation; submit a new destroy with the baseline's fence (exclusive again) |
| `STALE` | `id` absent | broken invariant (only this placement destroys it): fail closed |
| `DENIED` (members aboard, WP-F1 §1) | `(id, g)` live | keep the reservation; resubmit when a later publication shows the ship's frame without members, never on a timer |

**Failing closed** (WP-F1 §6 met as written). Any other combination — a lane receipt of another request, `UC_NO_DATA`
after the target, the rows above marked so — is a broken invariant, and a terminal session error ends everything anyway.
Both are handled alike: the game destroys nothing on the strength of a baseline, logs `UCSIM_IDENTITY_INVARIANT` with the
lane and request, and **closes the session** through N5b's `FailSession` path (grants fail closed; the scenario reports
the failure and offers a restart). The session's registry ends with it and its attachment's handles are retired by
detach (§4.5), so **no create is left live and unknown to the game**.

### 3.5 Failed placements and teardown

- **A failed placement after a proven `APPLIED`** (the Unreal level or actor failed, the registration refused, §4.1) is
  torn down; a refused create created nothing.
- **Teardown** (store, despawn, scenario end, a failed placement after stamping):
  1. flight input and the ship's reconciled orders stop;
  2. its members leave: a seated pilot stands (the seat released through its cleanup handle, which releases flight
     control), and from WP-F8 PR 4 walkers aboard leave by the rules' own commands;
  3. its held door and lift grants are released, its claims in flight abandoned (N5b's handles);
  4. `UC_DESTROY`, exclusive on the lane (§3.2), recovered by §3.4's table;
  5. once the destroy is proven, the handle is retired (§4.4), retried on `UC_BUSY` until `UC_OK` with the reservation
     kept (§3.4).
- **Scenario end and session close** run teardown for every live placement; what is pending when the session closes
  ends with it, and detach (§4.5) releases what was still held.
- **Every step is bound to the placement's session epoch** (§2.2): a step, retry or callback that runs after its
  session closed is dropped at the queue or the arbiter, never resolved against the replacement session's ships.
- **And to its placement token** (review r5, finding 1). Each placement **attempt** gets a token from a per-session
  counter (from 1, `u64`) when it is reserved, before its create is queued; a token is **never reused within its
  session**, whatever happens to the attempt (`Failed`, `Gone`, or a create still pending). The ledger is keyed by
  token, the reservation of the requested id names the token holding it, and every teardown step, retry and callback
  carries `(session epoch, token)`. At submission the queue resolves the token: a token whose placement is `Gone` or
  `Failed`, or which is not the holder of the id's reservation, resolves to nothing and the request is dropped
  (counted with the stale-session drops, `UCSIM_STALE_PLACEMENT`). So a delayed destroy or teardown step of a first
  placement of `X` never takes the fence of a later placement of `X` in the same session.

### 3.6 Ad hoc ships

`/sim/ship/create` takes a vehicle class, a content frame, a position in millimetres and an orientation: the RPC caller
is an input source, like a player, and the pose is canonical (never an Unreal transform). It is `UC_CREATE` under §3.1's
id, on the identity path above, and returns the placement reference `{session_epoch, placement}` (`placement` the
attempt's token, §3.5) beside the id. `/sim/ship/destroy` takes that reference and runs teardown; a reference of another
session epoch, or whose token's placement is `Gone` or `Failed`, is refused (409) and submits nothing. A reference is good
from the moment it is returned: a destroy that comes before the create's receipt drops a create that is not admitted yet, and
otherwise tears the ship down when the receipt is in, unpresented and unregistered. PR 1's identity tests use these routes.

### 3.7 The transitional policy for ships Unreal places (PR 1, until PR 2)

In PR 1 the scenario's prepared ships, Garage retrievals, `/ship/spawn` and cargo scenarios' extra vehicles are still
placed by Unreal: they have no canonical incarnation until PR 2 spawns them on pads. **In a bundle session they are
local** (`SCGrants::IsLocal`, the immediate arbiter) for their seats, doors and lifts, explicitly, and their pilot seat
carries no flight control. Their Garage fleet record (`UC_GARAGE`) and pads stay on the shared arbiter.
- **What changes from N5:** in a bundle scenario (only `phase1_route` until WP-F8 PR 1), a fleet ship's seat, door and
  lift races across PIE clients are no longer arbitrated, between PR 1 and PR 2. N5's Authority gate keeps running on
  legacy scenarios (`c2_hangar`), where nothing changes.
- **A ship whose class has no vehicle section in the bundle** (WP-F1 §6: "a class without one stays local, as today")
  stays local in a bundle session, before and after PR 2.
- PR 2 replaces this policy for scenario and Garage ships (§13).

## 4. The registrar: incarnation handles and authority (`ucsim`, `uc-rules` grants; `UC_CAP_INCARNATION`)

Generations restart in every session, and two PIE clients each place their own copy of a fleet ship (WP-F8 §18). A
bundle session's ship resources therefore belong to **an incarnation handle the registrar allocates**.

### 4.1 Handles and resource ids

- **The handle.** `registrar_register(session, ship, generation, rows, count, &handle)` (§7.1), called when the
  incarnation is stamped, allocates `h` from a **registrar-wide counter: handles are 1 … 2⁴⁰ − 1**, never reissued; the
  allocation that would pass 2⁴⁰ − 1 is refused (`UC_FULL`). With the registrar living for the process (§2.1), a handle is
  never reissued while the process lives. The registrar records `h → (attachment, ship, generation)` and an index
  `(attachment, ship, generation) → h`.
- **Rows.** Each row is a ship seat (its `local` pose index and pilot flag), a ship door or a ship lift, with an
  `index` (a seat's `local`: its index in the vehicle's complete pose array, §2.4, the index WP-F8's `Seat.pose` and
  `UC_SEATING` use; a door's or lift's ordinal in the actor's doors or lifts, stable for the actor's, and so the
  incarnation's, lifetime). **Zero rows is valid** (a ship with no seat, door or lift): the handle is allocated and
  nothing else.
- **The seat rows' pilot flag** (review r4, finding 1). The bundle carries none (§2.4), so the game derives it from
  the **prepared seat role**: a seat runtime route whose role is the driver's is the pilot seat (the rule the game uses
  today, `SCSeatRuntime.cpp:185–189`). The route is joined to its pose **on the full pose id**, formed from the route's
  seat instance id and attachment bone exactly as the pack writer forms it (`<instance id>/<attachment bone>`,
  `sim_pack.rs:303–309`), never on the bone name alone or an ordinal. A `Seat` pose with no matching route gets a row
  with pilot 0 and is reported; a route that matches no `Seat` pose, or two routes matching one pose with different
  roles, fail the registration by name (Declared bridge, §11).
- **Exact rows only** (review r4, finding 8). The registered `(h, kind, index)` set is the **only** set of ship
  resources that exists: every ship operation — claim, write, use, renew, release and the decision of each — requires
  the exact registered row at **decision** time (`Grants::apply`), not merely a live handle of the caller's attachment.
  An id that decodes to an owned handle but names an unregistered index, or a registered index under another kind (a
  door operation on a seat-only index), is denied and **allocates no lease row**: the on-demand lease creation of the
  shared kinds (`grants.rs:258–267`, `:290–303`) never applies to `UC_SHIP_*`. So the leases under `h` are at most its
  rows plus `ShipFlight(h)`, inside §4.7's accounting.
- **Ids.** Kinds `UC_SHIP_SEAT`, `UC_SHIP_DOOR`, `UC_SHIP_LIFT` (§Numbering), resource id **`(h << 24) | index`** with
  `index < 2²⁴`: a bijection in a namespace of its own, disjoint from every legacy and shared key. No hash.
- **Flight control** of a pilot seat is `ShipFlight(h)`, internal to the registrar: taken with the seat, released with
  it.

### 4.2 Authority by attachment mode

The session selects the pilot-authority source by **its attachment's mode first** (amends WP-F4 §3's mechanism for bundle
sessions; legacy sessions unchanged):
- **A strict (bundle) session** reads only handles. For each live ship it has registered, it reads
  `lease(ShipFlight(h))` and queues `UC_PILOT` when that epoch exceeds the ship's stored pilot epoch (a new incarnation's
  is zero, WP-F4 §3). **A ship it has not registered gets no pilot transition at all** — in particular none from
  `FlightControl(ship)`, whatever another (legacy) session holds under that id. No pilot floor is consulted. Pending
  transitions are coalesced by `(ship, generation)`; an older generation's queued transition executes `STALE`.
- **A legacy session** keeps `FlightControl(ship)`, the per-id floor and per-id coalescing exactly as at `0616667`.
- **Every ship in a bundle session is strict**: its placement registers it before anything can claim its seats, so
  there is no dual mode inside a bundle session (the transitional local ships of §3.7 have no canonical incarnation).

### 4.3 Strict attachments

**Strict is selected explicitly** (review r4, finding 3). An attachment is strict only when its session was opened by
**`uc_create_strict_with_pack`** (§7.1), which requires a nonzero `registrar` and `actor` and `mode = UC_LIVE`. A bound
session opened by `uc_create` or `uc_create_with_pack` — what every existing v3 client calls, with the same frozen
`UcConfig` fields — is **always legacy**, whatever its content: its `UC_SEAT`, `UC_LIFT` and `UC_POSE` work as at
`0616667`, and its attach releases nothing. The library never infers strict mode from a bound pack, so an old-prefix
client opening a bundle keeps its legacy seat behaviour beside a new client's strict session on the same bundle.

**A deterministic strict fixture for the corpus** (review r5, finding 7). The public strict constructor is live only,
and a live registrar's admission and delivery ticks follow the wall clock (`registrar.rs:86–92`), while the
arbitration corpus opens offline clients, steps them with `uc_step` and witnesses admission and effective ticks
(`uc-conformance/src/arbitration.rs:98–104`, `:347`). So the strict corpus cases run through a **privately stepped
strict fixture**: a crate-internal constructor behind a `ucsim` cargo feature that only `uc-conformance` and `ucsim`'s
own tests enable (never in the shipped library, never in `UcApi`), which opens an **offline** session attached strict
to an offline registrar and runs the **production** registrar decision, registration, retirement and detach paths;
only the clock differs. The corpus runs through `check_determinism.ps1` on both targets. The public
`create_strict_with_pack` keeps its own live ABI tests (§7.5, §9). **How the corpus reaches it** (review r6, finding 6):
`uc-conformance` is a separate crate, and a feature cannot widen a `pub(crate)` function, so `ucsim` exposes a
**feature-gated public Rust wrapper**, `ucsim::fixtures::open_strict_offline(registrar_token, actor, config, pack)`,
compiled only with the `fixtures` feature, which calls the crate-private constructor and returns the session handle
the existing runner drives with `uc_step` (`arbitration.rs:82–104`). `uc-conformance` enables `ucsim/fixtures` in its
own dependency entry; the library built for the game (`build_ucsim.ps1`, the `cdylib`) does not, and `UcApi` is
unchanged.

A bundle session attaches its actor **strict**. A strict actor:
- may not use `UC_SEAT`, `UC_LIFT` or `UC_POSE` (refused at admission, `UC_INVALID`); its ship resources are the
  `UC_SHIP_*` kinds, granted only when the handle exists, **belongs to its own attachment** and **has the exact row**
  (§4.1; checked in `Grants::apply`, so a retirement between admission and decision still denies);
- keeps the shared kinds: `UC_PAD` (WP-F7's content resource ids, Part B), `UC_GARAGE` (`FleetId`) and `UC_DOOR`
  (environment doors, request-path keys, WP-N5), as today. An environment's lifts, which a strict actor cannot key as
  `UC_LIFT`, are local in a bundle session (the immediate arbiter, like §3.7's ships) until WP-F8 Part B's canonical
  lifts;
- **never writes a presentation observation back** (§5, "No write-back"): its door writes carry only the ordered
  target, its lift writes only the holder's calls.

**The legacy-to-strict switch.** The game instance's actor first attaches through a legacy session (§2.2); it may hold
legacy seats there. **A strict attach** — only through `uc_create_strict_with_pack` — **first releases every `UC_SEAT`
and `UC_LIFT` lease the actor holds**, through the existing release path (a seat clears the pose to walking and releases
its legacy `FlightControl`), under the registrar's lock, before the attachment becomes strict. Other legacy leases
(pads, Garage records, environment doors) stay as they are. So the actor's first strict claim is never blocked by a
legacy seat (`grants.rs:232`), and no legacy client's seat is ever released by someone else's attach (the release is
the attaching actor's own leases only).

### 4.4 Retirement

`registrar_retire(session, ship, generation)` (§3.5 step 5; WP-F8 B4: "F9 reclaims destroyed incarnations'"):
1. **ownership and liveness first, before any mutation:** the handle is looked up by `(the caller's attachment, ship,
   generation)`; **absent is a no-op** (`UC_OK`, nothing done: a second retirement, or never registered); present while
   that incarnation is still live in the caller's session is `UC_INVALID` (retirement cannot strand an active canonical
   pilot);
2. under the registrar's lock, in one step: every lease held under `h` is released through the existing release path —
   a held seat clears its holder's pose (walking, pose epoch + 1) and releases `ShipFlight(h)`, using the seat metadata
   still present — and then the handle, its index entry, its rows and every lease row under it are removed.

Nothing of `h` remains in F9's structures and F9 keeps no history of it. Handles are never reissued, so nothing naming
`h` can ever reach a newer incarnation. **What a delayed caller observes** (review r4, finding 9) follows N5's
admission and terminal records (`State::admitted`, `registrar.rs:150–160`; outcomes, `:193–215`), which are N5's and
which retirement does not touch:
- **An exact retry of a request admitted before the retirement** (same actor, request id and bytes, e.g. after a lost
  acknowledgement) returns its **original admission**, and its view its **original, immutable terminal** — `GRANTED`
  if the claim was granted before the retirement — even though the lease it granted no longer exists. The view's live
  fields (`holder`, `epoch`, `value` of the target) show the target now: no row, holder 0.
- **A fresh request naming `h`** (a new request id: a late claim, write or release) is admitted and its decision
  **denied** (no handle).
- **In both cases the view's pose is the actor's current pose and pose epoch**, read at the view, never a value
  derived from `h`: walking with the epoch retirement left if the actor has done nothing since, or **seated in the
  replacement incarnation's seat**, with that claim's epoch, if it already claimed it. The game takes the view's pose
  as its baseline (N5b's rule): a "not granted" release of the old seat never stands a player whom the view shows
  seated in the new seat.

WP-F8 B4, which bounds N5's admission and terminal records, must preserve both behaviours inside its retention window
(§8.1).

### 4.5 Detach

Closing or replacing a session detaches its actor (`Registrar::detach`). For a strict attachment, detach also **retires
every handle of that attachment** (§4.4 step 2 for each), so a replacement session's actor holds no ship seat and can
claim at once. Shared leases keep N5a's rule (fenced until release or expiry).
- **Busy:** detach takes the registrar's blocking lock, as `stop` does, so it is never `UC_BUSY`.
- **Failed:** a poisoned registrar makes the cleanup untrusted: `uc_stop` returns `UC_POISONED` (a new return of an
  existing code), and so does `uc_destroy` when its detach found the registrar poisoned (no cleanup runs on that state).
  Each answer is taken from the lock the call acquired, so a client panicking inside the registrar while another one
  waits in its shutdown is reported, never a clean stop (review r5 #5). `Close` reports either (§2.2), and the instance
  fails closed. The registrar is replaced only by restarting the process.
- **Expiry first:** a seat whose lease expired before the close was already released by expiry; detach finds nothing.

### 4.6 What this guarantees, and what stays shared

- A re-created ship (`generation + 1`, or generation 1 in a replacement session or another PIE client) has a new handle
  and so new seats, flight control, doors and lifts: no lease, door value, lift state or pilot epoch is inherited.
- A delayed operation of the old incarnation is denied by the registrar (no such handle) or is `STALE` in the session;
  one made under an earlier **session** never reaches the registrar or the session at all (§2.2's epoch check), which
  is what covers a replacement session's `(X, 1)`, whose generation and fences equal the old one's.
- One session can never use or retire another's handles.
- **Shared, explicitly:** pads, Garage fleet records and environment doors across sessions, and every N5 resource in
  legacy sessions (the Authority gate's races run there and in the arbitration corpus). A bundle session's ship seats,
  flight control, doors and lifts are per session in Phase 1; sharing them is WP-F8's Phase 2 follow-up.

### 4.7 Memory

- **F9-owned structures** — the handle table, the `(attachment, ship, generation)` index, the rows, the `ShipFlight`
  leases, the session's `(ship, generation) → h` map, and their temporaries — hold entries for **live handles only**
  (§4.4 keeps no history). Caps per registrar: **65,536 live handles** and **65,536 ship resource rows**; **256 rows per
  registration** is a per-call shape limit (§7.1). Beyond a cap a registration is `UC_FULL` and the placement fails.
- **PR 1 measures what F9 owns**: the byte cost of each structure is derived in PR 1 from the containers it chooses
  (node and capacity overheads included, not a payload sum) and asserted against a counting allocator around F9's
  operations alone.
- **The whole registrar's bytes are gated after WP-F8 B4** (which bounds the admissions and terminals the registrar
  keeps today): B4's hour proof includes F9's churn (a pilot seat costs two leases: the seat and `ShipFlight(h)`). Until
  then PR 1 reports the total, ungated. **Stated growth until B4** (holistic review F9-3): the process registrar lives
  until module shutdown (§2.2), so its per-request admissions and terminals (WP-F8 B4's subject) grow for the process's
  lifetime, not a session's. The game's own audit keeps **counters**, not per-request sets: the lane queue's first
  acceptances (a per-lane watermark of the request ids it assigns) and the arbiter's (a flag on each request record).

## 5. One submission path, and nothing flows back

**The rule** (`docs/04-persistent-universe.md` §2, §3): no gameplay mutation outside a core command, and never Unreal
mutating sim state.
- **One path.** `FUCSimSession::Submit` and `SubmitInOrder` become private to the session wrapper, callable only by
  `FUCLaneQueue`. Every producer — the identity ledger, `/sim/submit`, the toy content under `-UCSimToy`, and Part B's
  input — goes through it. The corpus runner keeps its own offline session. Every submitted request is recorded
  `(lane, request_id, kind, producer, session epoch)`, and a request whose session epoch is not the open session's is
  dropped before submission (§2.2).
- **Typed provenance.** The command builder (`Private/Sim/UCCommandBuilder.cpp`) takes only `UCCanon` types, whose
  constructors are private to their allowed sources:

  | Type | Constructed only by |
  | --- | --- |
  | `FCanonIncarnation`, `FCanonFence`, `FCanonEpoch` | the publication reader and the registrar outcome reader |
  | `FCanonContent` (vehicle, destination, pad, frame ordinals and ids) | §7.2's content queries and the record reader |
  | `FInputFraction`, `FInputMode` | the device input sampler and the scripted transport (Part B) |
  | `FCallerPose` | the RPC parser for `/sim/ship/create` (an external input, logged as such) |

  Presented values (`FVector`, `FTransform`, the anchor, interpolation results, traces) have no conversion into them.
- **The grant path too.** Grant requests are built from the same types (keys from handles and content; values from the
  registrar's own reads). **The legacy pose producer is off for strict attachments**: `SamplePose` does not run in a
  bundle session, and the registrar refuses `UC_POSE` from a strict actor (§4.3). It stays available in legacy sessions
  for the N5 fixture.
- **No write-back from presentation** (review r4, finding 6). Disabling `SamplePose` is not enough: two more paths
  write what Unreal shows into the registrar (§1). For **strict attachments** — every grant a bundle session's arbiter
  submits, which in PR 1 includes the **shared environment doors** (`UC_DOOR`) as well as the registered `UC_SHIP_*`
  resources — they are specified as follows; legacy sessions keep N5's behaviour unchanged.
  - **Doors.** A door write carries only the **ordered target** (open or closed, locked or not), built from the order
    and the registrar's current value; the local access check (a lock order's access, a lift-driven door's lift
    authority) runs **before** the write and decides only whether to submit it — a refused order submits nothing.
    Once granted, the registrar's value is authoritative and the door is presented toward it. **A door that does not
    take it** (`PlayDoor` refuses, the door cannot move, the lift's authority ended between grant and play, the cargo
    path leaves another lock) **writes no correction**: the registrar keeps the accepted target, the failure is
    reported locally (`DOOR_PRESENTATION_FAILED door=… target=…`, a counter in `/grants/state`) and the door
    re-presents the registrar's value whenever it next syncs (`SyncDoorFromRegistrar`). The correction write
    (`SCShipLinkDoors.cpp:693–715`) and the "put back to `Base`" write run only for legacy attachments.
  - **Toggles** (review r5, finding 2). A toggle verb resolves its target from the **registrar snapshot** the write
    is fenced on — `open = !registrar value's open`, read with that epoch — never from `IsRigOpen` (today
    `SCVehicleLifts.cpp:343`). Two clients pressing the same toggle on the same registrar value therefore submit the
    same target; the first write wins and the second fails its fence.
  - **Secure and lock sequencing** (review r5 finding 2, review r6 finding 1). A secure order (`SecureShip`,
    `SCShipLinkDoors.cpp:775–795`) takes the door's open state from the **registrar snapshot** it reads for the door,
    never from `IsDoorOpen`:
    - **snapshot closed and unlocked** → no close is needed (`IssueDoorGrant` would answer it locally without a write,
      `:593–607`, so a "lock after the granted close" would have no trigger): the lock is submitted directly, fenced
      on the **observed epoch** of that snapshot;
    - **snapshot open** → the close is ordered, and the follow-up lock is submitted from the close's **granted
      outcome**, fenced on that close's **terminal epoch**; a denied close drops the lock;
    - **snapshot closed and locked** → satisfied, nothing written.
    In each case a competing write in between (another actor reopening the door) moves the epoch, so the lock fails its
    fence and the door stays as the competing write left it. The lock is never submitted from `!IsDoorOpen` after
    playback (`FinishSecureOrders`, `:799–808`, legacy only). The doorway-occupied check stays a **local veto**: it
    can stop a close from being submitted, never change what is written (the rule below).
  - **Lift consequences on shared doors** (review r6 finding 2). A lift's own playback — a leg that looks blocked by
    a gateway door (`SCLift.cpp:488–503`, `IsDoorOpen`/`IsDoorMoving` on the rigs), the redelivery that follows
    (`RedeliverDoorLinks`, `SCVehicleLifts.cpp:425–444`, `IsRigOpen`/`IsRigPlaying`), and the interactions a lift
    emits on arrival (`SendInteractionIn` with `EmittingLift`) — is **presentation only** in a strict session: it may
    replay the door's local playback toward the registrar's value, and it **never issues a registrar write**. A shared
    gateway door is written only from the **original input** (the press that queued the lift request, which already
    carries its door deliveries through `FencedDoorPlay`) or from an **accepted order**. So one lift input gives the same
    admissions on every client, whatever each one's playback.
  - **Cargo close and relock** (this round's own pass, below). `RestoreCargoDoorLocks` (`SCShipLinkDoors.cpp:833–849`)
    decides between a close and a lock from `IsDoorOpen` and `IsDoorPlaying`. Strict, it follows the secure rule above:
    the registrar snapshot decides (open → a close, then the lock at the close's terminal epoch; closed and unlocked →
    the lock at the observed epoch); `DoorInUse` and `DoorwayOccupied` remain local vetoes, retried on a later frame.
  - **Environment access** (own pass). `SCEnvironmentAccess.cpp:229–247` refuses a non-owner when the door
    `IsDoorLocked` or carries a pending cargo relock. Strict, the lock bit comes from the registrar snapshot, as
    `IssueDoorGrant`'s own refusal already reads it (`DoorOrderRefusalAt(…, Snap.Bits.bLocked)`); the door the request
    picks by its access geometry is the request's **target** (an input mapping, like aiming), and its write goes
    through `FencedDoorPlay`, resolved against the registrar.
  - **Lifts.** `PublishHeldLifts` (`SCVehicleLifts.cpp:133–152`) does not run for strict keys. A strict ship lift's
    lease value holds only the **holder's calls** (the stops requested through the lift's interactions: inputs), never
    the Unreal runtime's current stop, chosen leg, queue order or arrivals; the lift runtime plays from the registrar's
    value, and its state is presentation, local to the instance. **Release** is driven by inputs and lease events
    only: the grant is renewed when the holder makes a call and released by the holder's explicit release (teardown,
    leaving control through the interaction) or by the registrar's expiry, `TTL_TICKS` after the last renewal — never
    when the Unreal carriage reports idle (`ReleaseIdleLifts`, `SCVehicleLifts.cpp:267–279`, legacy only). In Phase 1
    strict ship lifts are per session (§4.6), so no other client reads them; canonical lift state is WP-F8 Part B's
    `UC_LIFT_CALL`. Environment lifts are local in a bundle session (§4.3), chosen per resource (below).
- **The arbiter is chosen per resource** (review r5, finding 8). `SCGrants::For(const ASCVehicle*)` picks one arbiter
  for the whole actor (`SCGrants.cpp:122–126`), but a bundle session's environment needs the immediate arbiter for its
  lifts and the shared one for its doors. PR 1 adds `SCGrants::For(const ASCVehicle&, ESCGrantKind)` (the key's kind
  decides: an environment's `Lift` → immediate in a bundle session; its `Door` → shared; §3.7's local ships → immediate;
  registered `UC_SHIP_*` → shared) and uses it at **every** arbiter choice that names a key: initial claims and writes,
  lift authority checks (`LiftAuthorityNow`, `SCShipLinkDoors.cpp:549`), the `IsShared` gate of a press
  (`SendInteractionIn`), lift-driven door consequences, renewals, releases and cleanup. The per-actor overload remains
  only where no key is involved.
- **The rule, and the inventory of PR 1's write paths** (review r6: one pass over Part A's production code so that
  PR 1 meets no third case). For a strict registrar write, **what is written and whether a write is triggered** come
  only from an input, an accepted order or the registrar's own state (a snapshot with its epoch, an outcome, an
  expiry). Rendered Unreal state may only (a) present, or (b) act as a **local veto** that stops a write from being
  submitted and never changes its value (a doorway occupied, a door in use, the press's reach). A veto differs between
  clients only as two players' inputs differ. Every call site that submits a registrar write at `0616667`, with its
  strict rule:

  | Call site | Trigger and value at `0616667` | Strict rule (PR 1) |
  | --- | --- | --- |
  | `SendInteractionIn` press → `FencedDoorPlay` (`SCVehicleLifts.cpp:343–352`) | input; a toggle's target from `IsRigOpen` | target from the registrar snapshot (Toggles) |
  | Lift arrival / emitted interactions → `FencedDoorPlay` | lift playback | presentation only (Lift consequences) |
  | `RedeliverDoorLinks` → `FencedDoorPlay` (`:425–444`) | blocked-leg playback, `IsRigOpen`/`IsRigPlaying` | presentation only (Lift consequences) |
  | `IssueDoorGrant` → `WriteAt` (`SCShipLinkDoors.cpp:646`) | order + snapshot | unchanged: already registrar-driven |
  | Door correction → `WriteAt` (`:709`) | `IsDoorOpen` after playback | legacy only (Doors) |
  | `SecureShip` close / lock (`:775–795`) | `IsDoorOpen`, then playback | snapshot; lock at the observed or terminal epoch (Secure) |
  | `FinishSecureOrders` lock (`:799–808`) | `!IsDoorOpen` after playback | legacy only; strict uses the close's outcome (Secure) |
  | `RestoreCargoDoorLocks` close / lock (`:833–849`) | `IsDoorOpen`, `IsDoorPlaying` | snapshot, as Secure; in-use and occupied are vetoes (Cargo) |
  | `SCEnvironmentAccess` → `FencedDoorPlay` (`SCEnvironmentAccess.cpp:246`) | request; `IsDoorLocked` refusal | lock bit from the snapshot (Environment access) |
  | `SCLightControl` debug door orders (`SCLightControl.cpp:191`) | console input; shared path resolved by `FencedDoorPlay` | unchanged (the recorded state is consulted only on the non-shared path) |
  | Lift claim (`SCVehicleLifts.cpp:78–80`) | press | unchanged: input |
  | `PublishHeldLifts` → `Use` (`:149`) | runtime stop and queue | legacy only (Lifts) |
  | `ReleaseIdleLifts` → `Release` (`:276`) | carriage idle | legacy only; strict on input or expiry (Lifts) |
  | Seat claim and release (`SCSeatRuntime.cpp:222–303`) | the player's enter / exit input, teardown | unchanged: input (the release's timing follows the exit, and strict seats are per session, §4.6) |
  | `SamplePose` → `UC_POSE` | `GetActorLocation` | off for strict attachments (above) |
  | Garage claim and release (`SCGarageSubsystem.cpp:502–562`) | the Garage's input | unchanged: input |

  A new call site that submits a strict registrar write is added to this table by the PR that adds it.
- **Audit.** Matching publication events alone can lose its evidence: a direct submit that executes inside a
  publication-history gap leaves no event in the next baseline, and an admitted live `UC_THRUST` that expires leaves a
  receipt and no event (`host.rs:244`, `:342`; review r5, finding 6). The arbiter's own record is likewise no
  independent witness of a direct grant call. So PR 1 adds **independent first-admission counts**, kept by the library
  at admission: `admitted_counts(session, &commands, &grants)` (§7.1) returns the number of caller commands the host has
  admitted (`UC_ACCEPTED`) in this session and the number of grant requests the registrar has admitted (`UC_ACCEPTED`,
  first admissions only; an exact retry returning its original admission is not counted) for this session's attachment
  (0 when unbound). The audit requires `commands` to equal the queue's accepted count and `grants` the arbiter's at
  every frame of an automation run; publication events are still matched to queue records where present, but the
  counts decide. A difference is a bypass, counted and failed in every automation run, the session and the counts
  named. Gaps and expiries change nothing: the counts are taken at admission.
  **The game-side counts are audit counts, not workflow counts** (review r6, finding 3). The arbiter's `Count.Admitted`
  is incremented only once an acknowledgement is handled, so with an acknowledgement dropped (`UCGrantSubsystem.cpp:609–
  630`, the dropped-acknowledgement test `UCGrantPIETests.cpp:308–323`) the library would be one ahead for a frame or
  more. The arbiter therefore keeps its own **audit set per attachment, keyed by request id**: a request id is added on
  the **first `grant_submit` return of `UC_ACCEPTED`**, before any acknowledgement handling (a dropped acknowledgement
  included), and its size is compared with `grants`; a retry of an id already in the set adds nothing. The queue does
  the same for commands (keyed by `(lane, request_id)`, added on the first `UC_ACCEPTED` disposition). Tests: the
  counts equal while an acknowledgement is outstanding and after its retry; the direct-submit control still fails.
- **Negative controls** (PR 1), each of which must be detected:
  - a test-only raw session submit outside the queue: the audit reports it — also when the submit is made and executed
    **during a forced publication resync** (the latch's reads skipped past the history), so no event of it survives;
  - **a direct ABI grant submission** (test-only `grant_submit` on the session handle, outside the arbiter): the
    registrar's admitted count exceeds the arbiter's and the audit fails naming the attachment;
  - **the real grant path:** the legacy pose producer forced on in a bundle session (a test switch) — the registrar
    refuses every `UC_POSE`, the actor's registrar pose (`x_mm`, epoch) is unchanged, no admission is recorded, and the
    session's state hashes equal a run without the switch;
  - **perturbed presentation on the production paths:** in a bundle session, a shared environment door ordered open
    with its presentation forced to fail (a test hook makes `PlayDoor` refuse, or the shown state differ), and a held
    strict ship lift whose Unreal runtime is moved to another stop and queue by a test hook — the registrar's door
    value stays the accepted target and the lift's value the holder's calls, compared with a control run without the
    hook; no correction or publication is admitted (the registrar's count equals the control's); the door's local
    failure is reported. **Perturbed before the decision** (finding 2): the rendered door state inverted **before** a
    toggle press, the rendered close made to look open **before** a secure order's completion, and the carriage made
    to report idle **before** a lift's release point — in each case the admissions, the registrar values and the
    holders equal the control's (the same toggle target, the lock submitted from the accepted close, the lift held
    until its input or expiry). The same hooks in a legacy session still correct, publish and release on idle (N5
    unchanged);
  - **secure and cargo sequencing from the snapshot** (review r6 finding 1): a secure order with the rendered state
    inverted, from both starting states — a door **closed and unlocked** in the registrar but rendered open (no close
    submitted; the lock at the observed epoch) and a door **open** in the registrar but rendered closed (the close, then
    the lock at its terminal epoch) — and in each, a **competing reopen** by a second client between the snapshot and
    the lock: the lock fails its fence and the door stays open. The same two starting states through
    `RestoreCargoDoorLocks` (own pass);
  - **lift consequences stay local** (finding 2): an environment lift linked to a shared gateway door, its gateway
    playback perturbed (rendered closed or stuck playing) before the lift's blocked-leg retry — no registrar admission
    from the retry or from the arrival's emitted interactions, the two clients' admissions for the same lift input
    identical, and the door written only by the original press;
  - **per-resource dispatch** (finding 8): on **one environment actor** with a door and a lift in a bundle session, a
    lift call (immediate: no registrar admission for it, the grant count unchanged) and a two-client race on its door
    (shared: one winner, two registrar admissions) — the environment from the scenario where one has both, else the
    grant tests' fixture actor registered as an environment;
  - a test-only grant write whose value is derived from a presented transform (through a test-only constructor of the
    value type): the audit names the producer, and the registrar state differs from the control run, which the test
    detects by comparing the registrar's view of the resource with the control's.
  Part B adds the presentation-independence runs (§18).

## 6. The command log: moved to Part B (§18.1)

Round 4 moved the host command log, `log_control`, `log_read`, `UcLogEntry`, `UC_CAP_LOG` and `/sim/record` out of
Part A: their consumers (the independence test, WP-F7 B-2's replay of system commands, WP-F8 r5-20's real-pack logs)
are all Part B's, and review r4's findings 4, 5 and 7 change their contract (§23). PR 1 allocates none of their slots,
advertises no `UC_CAP_LOG` and adds no record for them; PR 1's tests check pilot claims, releases and stale transitions
directly (§9). The section number is kept so that references stay stable.

## 7. ABI additions (PR 1)

No v3 record grows and nothing canonical changes (no encoding, checkpoint, `RULES_VERSION` or corpus change). Slots are
appended per §Numbering. New records are little-endian, 8-byte aligned, asserted in Rust and C, and staged with the
generated header.

**Common rules for every new slot.**
- **FP mode first:** in another mode the call returns `UC_BAD_FP_MODE` before reading any argument and **writes
  nothing**.
- **Wire widths and records** follow WP-F1 §3: generations are `uint64_t` on the wire (a value above `u32::MAX` names no
  live incarnation); **input** records and plain input arrays have a fixed layout for the major (`size` exactly the
  published size, `version` 3, reserved fields zero); **output** records take the caller's `size` (at least the v3.0
  size) and receive the largest published prefix that fits, the rest of the caller's size zero-filled, `size` set to the
  prefix.
- **Arguments:** a null pointer with a non-zero count or capacity, or a null output the call must write, is `UC_INVALID`.
- **Outputs on failure:** a failed call writes nothing, with **one exception**: `content_id`'s `UC_TOO_SMALL` writes
  `*required` (not `bytes`); a sizing call passes `bytes` null with `capacity` 0 and gets `UC_TOO_SMALL` with `*required`,
  or `UC_OK` with `*required` = 0 for an empty id. (`create_strict_with_pack` follows `uc_create_with_pack`'s own
  output rule: the handle is null on failure, untouched on `UC_BAD_FP_MODE`.)
- **Shape versus capacity:** a request that breaks a per-call shape rule (a count above a per-call limit, an index of
  2²⁴, a repeated row) is `UC_INVALID`; one that is well formed but would pass a registrar capacity (handles, rows) is
  `UC_FULL`.
- `UC_BUSY` as everywhere for nonblocking calls.

### 7.1 Incarnation handles (`UC_CAP_INCARNATION` = 2,097,152)

| Slot | Contract |
| --- | --- |
| `create_strict_with_pack(config *const UcConfig, bytes *const u8, len u32, out *mut *mut UcSession) → u32` | `uc_create_with_pack`'s contract (config, digest and section checks, the output rule), plus: `mode` must be `UC_LIVE` and `registrar` and `actor` nonzero (else `UC_INVALID`); the attachment is **strict** (§4.3), and the attach first releases the actor's own legacy `UC_SEAT` and `UC_LIFT` leases (the switch). The only way to open a strict attachment; `uc_create` and `uc_create_with_pack` always attach legacy (finding 3) |
| `registrar_register(session, ship u64, generation u64, rows *const UcShipResource, count u32, handle *u64) → u32` | the session bound and strict, `(ship, generation)` a live ship of that session; atomic: on `UC_OK` a new handle (§4.1) is written to `*handle`, else nothing changes; `count` 0 to 256 (above: `UC_INVALID`); `(kind, index)` pairs distinct; `index < 2²⁴`; a second registration of one incarnation `UC_INVALID`; caps `UC_FULL` |
| `registrar_retire(session, ship u64, generation u64) → u32` | §4.4: absent → `UC_OK`, nothing done; the incarnation still live → `UC_INVALID`; else releases and removes everything under the handle; nonblocking: `UC_BUSY` changes nothing and the caller retries (idempotent, §3.4) |
| `admitted_counts(session, commands *u64, grants *u64) → u32` | any session: writes the number of caller commands the host has admitted with `UC_ACCEPTED` in this session, and the number of grant requests the registrar has admitted for this session's attachment (first admissions with `UC_ACCEPTED`; an exact retry returning its original admission is not counted; 0 when unbound), each counted at admission by the library (§5's audit); both outputs written together or neither |

`UcShipResource` (24 bytes, 8-byte aligned, a plain input array, fixed for the major): `size u32` (0), `version u32` (4), `kind u32` (8:
`UC_SHIP_SEAT`, `UC_SHIP_DOOR`, `UC_SHIP_LIFT`), `index u32` (12), `pilot u32` (16: 0 or 1, seats only), reserved
`u32` (20). The game forms each id as `(handle << 24) | index`. `registrar_create`, `registrar_seats`, `UcSeatSpec`
and the legacy kinds are unchanged.

**The 256-row bound** (register row, §10): one registration describes one ship; 256 covers the route's ships with room,
and it bounds the call's work under the registrar's lock. **The evidence is the real array** (review r6, finding 4): a
vehicle pack cannot give it — `uc_pack::Pack` has `Seat` poses and generic apertures (landing gear and panels
included) and no lift table (`uc-pack/src/lib.rs:39–83`, `sim_pack.rs:349–379`), while §4.1 numbers door and lift rows
by their ordinals on the **prepared actor** (`SCGrants.cpp:204–239`). So PR 1's archive test (a game automation test,
ignored without the archive) builds each ship's `UcShipResource` array with the **production row builder** — the
same function registration calls, given the prepared actor and its vehicle content — and reports the array's length
and its per-kind totals (`UC_SHIP_SEAT`, `UC_SHIP_DOOR`, `UC_SHIP_LIFT`), asserting each ≤ 256. The ships: the C2 and the
Golem as prepared actors from whichever scenario carries them at the time (`phase1_route` before WP-F8 PR 2,
`phase1_clearance` for the C2 after it; review r5 finding 9), and the Gladius placed by the existing ad hoc spawn path
with the vehicle pack the test writes for it. **A ship needing more** is refused (`UC_INVALID`, the count named): its placement fails; raising the
bound is a register change.

### 7.2 Content queries (`UC_CAP_CONTENT` = 4,194,304)

| Slot | Contract |
| --- | --- |
| `content_count(session, kind u32, out *u32) → u32` | the number of items of a kind |
| `content_item(session, kind u32, index u32, out *UcContentItem) → u32` | one item, by the output-prefix rule; `UC_INVALID` out of range |
| `content_id(session, kind u32, index u32, bytes *u8, capacity u32, required *u32) → u32` | the item's id, UTF-8, no terminator; no length limit (any id the bundle admits) |

Kinds: vehicle 1, environment 2, pad 3 (Part B: `UC_UNSUPPORTED` until PR 2), destination 4, body 5, seat 6, content
frame 7.

`UcContentItem` v3.0 (120 bytes): `size u32` (0), `version u32` (4), `kind u32` (8), `index u32` (12), `frame u32` (16: an
environment's binding frame, **0 for an environment no frame binds** — content frame ids start at 1 and 0 is the root
(`registry::ROOT`), which binds no environment, so 0 means "no binding" for an environment row only; a destination's,
body's or pad's frame; a frame's own id), `owner u32` (20: a seat's
vehicle ordinal, a pad's environment ordinal, a frame's parent), `flags u32` (24: bit 0 a destination's
`on_parent_surface`, bit 2 a frame spins; bit 1 is reserved for a seat's pilot flag and bit 31 for "seat flag known",
**both zero in v3.0**: the content carries no pilot flag, §2.4, review r4 finding 1; every other bit zero), `local u32`
(28: a seat's index in its vehicle's complete pose array, §2.4), `resource u64` (32: a pad's content resource id),
`value_mm [2] i64` (40: a
body's reference radius and atmosphere height, floor mm), `translation [3]` as `lo u64, hi i64` pairs (56: an `i128`
in s-units — a frame's exact translation in its parent; a pad's position in its frame), `orientation [4] i32` (104: a
frame's static orientation at 2³⁰, a spinning frame's at tick 0; a pad's orientation in its frame). Every field is
copied or exactly derived from `uc_rules::Content`; the radius rounding is WP-F5 F5-2's.

### 7.3 The command log: moved to Part B (§18.1)

`log_control`, `log_read`, `UcLogEntry` and `UC_CAP_LOG` (bit 2²³, reserved) are Part B's since round 4 (§6).

### 7.4 Not added

No environment-sample or capability array; no change to `uc_read`'s tiers.

### 7.5 Negotiation and compatibility

- The game uses a feature only when the library advertises its bit **and** the negotiated table's `size` covers every
  slot of the feature; otherwise legacy sessions only.
- Tests: an old client (a table prefix without F9's slots) runs unchanged on the new library; the new game against a
  table without them takes the legacy path; both merge-order outcomes compile-asserted by slot offset; every slot's
  invalid-argument cases; an **oversized** `UcContentItem` (the prefix written, the tail zeroed, `size` set) and an
  undersized one (`UC_INVALID`); a generation above `u32::MAX` (register: `UC_INVALID`; retire: no handle, `UC_OK`); guard
  bytes around every output for every outcome; each slot under a wrong FP mode (`UC_BAD_FP_MODE`, nothing written);
  `UC_CAP_LOG` not advertised and no log slot in PR 1's table.
- **An old-prefix client beside a strict one** (finding 3): one registrar; client A, a table prefix without F9's slots,
  opens the **bound** `phase1_route` bundle through `uc_create_with_pack` (actor A) and claims its legacy pilot seat
  (`UC_SEAT`, `registrar_create`/`registrar_seats` as today) — granted, its `FlightControl(ship)` taken, `UC_POSE`
  accepted; client B opens the same bundle through `create_strict_with_pack` (actor B); A's seat, pose and flight
  control are unchanged by B's attach, A's session never refuses a legacy kind, and B's legacy kinds are refused.
  `create_strict_with_pack` with `registrar` or `actor` zero, or `UC_OFFLINE`, is `UC_INVALID` with the handle null.

## 8. Interface contracts (Part A)

### 8.1 What WP-F8 Part B gets from Part A

| WP-F8 needs | F9 Part A provides |
| --- | --- |
| The game's session loading the scenario bundle (PR 4) | §2, with the `actor` and `interior` sections once WP-F8 PR 1 writes them |
| Placed ships' identity (PR 4) | §3: `FUCShipIdentity::Incarnation(placement)`, `PrimaryIncarnation()`, `OnStamped`, `OnGone`; pad-spawned ships from PR 2 |
| Incarnation-keyed seat and flight-control resources with each seat's pose index and pilot flag (PR 3) | §4, §7.1: a handle per incarnation, seat rows `(UC_SHIP_SEAT, index = local, pilot)` where `local` is the seat's index in the vehicle's **complete** pose array — the value of WP-F8's `Seat.pose` — ids `(h << 24) \| index`, `ShipFlight(h)`; the pilot flag from the prepared seat role joined on the full pose id (Declared bridge, §4.1, §11), since neither the pack nor `interior::Seat` carries one. `UC_SEATING`'s seat `(ship, generation, pose)` is the handle's ship and generation and the row's index. WP-F8's test catalog is replaced by this shape |
| Reclamation within B4's caps (B4) | §4.4–§4.7: retirement and detach remove everything under a handle at once; F9-owned memory measured in PR 1; the whole registrar gated in B4's hour proof with F9's churn included; inside B4's retention window, an exact retry returns its original admission and terminal and a fresh request on a retired handle is denied, each view with the actor's current pose and epoch (§4.4) |
| Exact or reconciled outcomes for door orders, lift calls and walk actions | §3.2: lane from the header; door orders and lift calls reconciled on a ship lane that also carries demands, `UC_WALK` with an action reconciled and with none latched on the walker's lane; exclusive only for identity requests |
| Real-pack replay logs (r5-20) | **Part B** (§18.1, open items 4, 5 and 7 in §23): Part A provides none |

### 8.2 What WP-F7 Part B gets from Part A

The process-lifetime registrar and strict attachments with shared `UC_PAD` keys (§4.3), the identity path that
`UC_PAD_SPAWN` joins as an exclusive request (§3.2, §3.4), `UC_ENV_DOOR` on its aperture's lane as a reconciled order
(§3.2), and the content queries whose pad kind Part B fills (§7.2). The recording its in-game route comparison and B-2
use is F9 Part B's (§18.1).

## 9. Tests and exit (Part A, PR 1)

Build: `cargo test --locked` on the changed crates with no warnings; the editor build of `UnrealCitizenEditor`;
`scripts/check_determinism.ps1` equal on both targets (unchanged rules; the arbitration corpus byte-identical; new
incarnation corpus files); `UnrealCitizen.Sim`, `UnrealCitizen.Grants`, the grant PIE tests and the scenario tests green.

**`ucsim` / `uc-rules`.**
- Layout asserts for `UcShipResource` and `UcContentItem`; §7's common rules and §7.5's cases, the old-prefix client
  beside the strict one included.
- Handles: allocation from 1; with the last allocated handle forced to 2⁴⁰ − 2, the next two registrations get 2⁴⁰ − 1
  and `UC_FULL`; never
  reissued across retire, detach and re-attach; ids round-trip and are disjoint from every legacy kind; zero-row
  registration; 256 rows accepted, 257 `UC_INVALID`; repeated `(kind, index)` `UC_INVALID`; the handle and row caps
  `UC_FULL`; one registration per incarnation.
- Authority by mode: a legacy session holding `FlightControl(X)` at epoch 5 beside a strict session that creates X and
  registers it 10 ticks later: **no `UC_PILOT` for X before registration**; then the strict actor's pilot-seat claim
  takes `ShipFlight(h)` at epoch 1 and `UC_PILOT (X, 1)` applies at the next tick.
- Re-creation: the strict actor claims, releases and re-claims X's pilot seat three times (`ShipFlight(h₁)` at epoch 6);
  X destroyed with **a transition still queued** and **the seat still held**; `h₁` retired (the seat released, the pose
  walking); X re-created at generation 2 and registered (`h₂`); the same actor's claim granted at once,
  `ShipFlight(h₂)` epoch 1, `UC_PILOT (X, 2)` applied; the queued generation-1 transition executes `STALE`; a delayed
  claim on `h₁`'s seat denied. The same sequence on a legacy ship gives the `0616667` outcomes.
- **Pilot transitions, checked directly** (they no longer go through a command log, §6): a bound pilot claim, its
  release and a transition made stale by re-creation. This is a **Rust** test (review r5, finding 5): it reads the
  exact stored values — the `ShipFlight(h)` lease epoch inside the registrar and the ship's stored pilot epoch inside
  the session's world — which no ABI publishes (`ShipFlight` has no caller-visible kind, `UcEntityView.authority_epoch`
  is fixed at 1, `host.rs:469`). It also checks what the ABI does publish: the claim view's `terminal`, `flight_ship`
  and `flight_epoch` (`registrar.rs:212–215`), the actor's pose and pose epoch, the `UC_PILOT` command event of each
  tick with its code, `UcActuation.pilot` (the holder, `host.rs:537`) and the `STALE` of the old generation's
  transition; every value compared with the expected sequence.
- Retirement: ownership checked first (another attachment's incarnation: no-op, nothing touched); the incarnation still
  live → `UC_INVALID`; nothing held; a seat held (the holder's later release "not granted", pose walking); after the
  seat's lease **expired**; twice (no-op); a claim admitted before and decided after it denied. **Delayed callers**
  (finding 9): a claim granted before the retirement whose acknowledgement was lost, retried with the same id and bytes
  afterwards → its original admission and terminal `GRANTED`, the view's target fields showing no row; the old seat's
  delayed release, sent after the same actor claimed `(X, 2)`'s seat → denied, the view's pose **seated in `(X, 2)`'s
  seat with that claim's epoch**, and the game's baseline keeps the actor seated.
- **Exact rows** (finding 8): on a zero-row registration, a door claim and a door write naming `(h << 24) | 7` → denied;
  on a ship registered with a seat at index 3 only, a `UC_SHIP_DOOR` claim and write on index 3 → denied; in each case
  the registrar's lease-row count and F9's row accounting unchanged.
- Strict attachment: `UC_SEAT`, `UC_LIFT`, `UC_POSE` refused; a foreign handle denied; shared `UC_DOOR`, `UC_PAD` and
  `UC_GARAGE` unchanged; **the switch** with a legacy seat held: released at the strict attach, the pose walking, the
  first strict claim granted at once; a bound `uc_create_with_pack` session stays legacy (finding 3, §7.5).
- `admitted_counts`: commands counted at admission (a live `UC_THRUST` that later expires counted once; `UC_LATE` and
  `UC_FULL` refusals not counted); grants counted as first admissions only (an exact retry not counted), per
  attachment, across both modes; grants 0 when unbound.
- Detach of a strict attachment with seats held and a pad held: seats released, the pad kept fenced; a poisoned registrar
  → `uc_stop` returns `UC_POISONED`.
- Content queries for kinds 1, 2, 4–7 against `uc_rules::Content` on the `phase1_route` bundle (ignored, archive) and a
  synthetic bundle with **two vehicles whose seat indices overlap** (query indices distinct, `local` and owners
  correct); **a vehicle whose pose array is `[Frame, Seat (pilot role), Pad, Seat]`** (finding 1): seat items with
  `local` 1 and 3, flags bits 1 and 31 zero, and the registration rows built by the game's join — index 1 with pilot 1
  from the driver role, index 3 with pilot 0 — matched on full pose ids; a route whose pose id differs only in the
  instance id matched to nothing and reported; an id longer than 4 KiB through `content_id` (a sizing call, then the
  id).
- **New arbitration corpus** (`arbitration-incarnation*.json`, Windows and Linux, through `check_determinism.ps1`; run
  on §4.3's privately stepped strict fixture with offline clients and `uc_step`, finding 7): two strict attachments
  registering the same `(X, 1)` (different handles, both pilot seats granted); a retired handle's delayed claim, write
  and release; a held seat retired; detach with seats held. The public `create_strict_with_pack` is covered by its own
  **live** ABI tests (§7.5's cases on a live registrar), outside the corpus. **Declared hole** (holistic review F9-9):
  the fixture is behind the `fixtures` cargo feature, never in the library built for the game, so WP-N1's Replay gate's
  DLL half (the corpus through `ucsim.dll` in the editor) does not run the incarnation corpus; it runs in Rust only, on
  Windows and Linux.
- **Content, an unbound environment** (finding 10): a world bundle with an extra environment section no frame
  references → `content_count(environment)` includes it, its `content_item` has `frame` 0, and its ordinal and id
  (`content_id`) are its section's.
- **Ordered toy commands** (finding 3): two `UC_THRUST` on one lane in one tick both admitted and applied, the velocity
  the sum of both; an expired live thrust `STALE`; `UC_CLAIM`/`UC_RELEASE` applied in an unbound session and refused
  `UC_BAD_COMMAND` in a bound one, with `/sim/submit`'s replies as at `0616667`.
- **F9-owned memory:** a churn test (216,000 ticks; two strict attachments each creating, registering, using and
  retiring an incarnation every 300 ticks, every third with its seat left held; delayed old-handle operations after
  each; one attachment detached and re-attached every 36,000 ticks) asserting at every tick that F9's structures hold
  only live handles, are back at their baseline after every retirement and detach, and stay within the derived bytes
  (§4.7). The whole registrar's bytes are reported, not gated.

**Game automation** (`UnrealCitizen.Sim.Identity.*`, `phase1_route` bundle, Golems by `/sim/ship/create` in Green
Glade's exterior frame at test poses).
- **Placed with an identity:** matched `APPLIED`, stamped `(id, 1)`, registered, its pilot seat claimed, `UC_PILOT`
  applied.
- **A failed placement:** the actor's level load forced to fail after `APPLIED` → torn down, tombstoned, retired; a create
  refused (an invalid vehicle ordinal) → `Failed`, the reservation released, nothing destroyed.
- **A denied destroy and its retry:** a body reframed into the ship's frame → `DENIED`; the body leaves → the retry
  `APPLIED`, no timer.
- **Lost receipts across a resync** (the latch's reads skipped for more than `UC_HISTORY_CAPACITY` ticks): an `APPLIED`
  create recovered and stamped; a create `DENIED` for a live id (made live by a test hook outside the reservation)
  recovered as denied, not taken as success; a destroy `APPLIED` whose tombstone publication was lost → retired, `Gone`;
  **the same, with the first retirement forced `UC_BUSY`** by registrar contention (review r5, finding 4) → the
  placement stays `Retiring` with its reservation, no second `UC_DESTROY` submitted, the retirement retried and `UC_OK`,
  then `Gone`, and the old handle's rows and leases reclaimed (F9's row accounting back at baseline);
  a destroy `STALE` because the ship was reframed between submission and execution → resubmitted with the new fence and
  then `APPLIED`; **an older demand admitted for a later tick** (by the test transport) beside a destroy: the destroy is
  targeted after it and its lane receipt is still the destroy's.
- **Before admission** (finding 10): the host's queue saturated by the test transport (128 pending) → a create gets
  `UC_FULL`, stays `Pending` with its lane closed, no receipt awaited and no `UCSIM_IDENTITY_INVARIANT`, then is
  admitted once the queue drains and recovered as `APPLIED`; the target sealed by a test hook immediately before the
  submit → `UC_LATE`, retargeted after every earlier command of the lane, admitted, its lane receipt its own; a full
  lane table (test-sized) → the create's placement `Failed` after 600 ticks by name, nothing created; a destroy
  refused `UC_FULL` retried on later frames until admitted, then `APPLIED`.
- **An unknown outcome with a pre-existing live id:** X live from a placement the test hook created; a create of X
  injected with its lane receipt forced to another request's → `UCSIM_IDENTITY_INVARIANT`, **no destroy submitted**, the
  session closed fail-closed, no entity live after the close; and the reservation refusing a second placement of a
  reserved id.
- **Re-creation while a seat and a door are held:** both held on `(X, 1)`; teardown releases them; `(X, 2)` registered;
  delayed old-incarnation operations — a seat claim and a door write on the old handle (denied), a demand with the old
  pilot epoch (`STALE`), a destroy naming generation 1 (`STALE`), a quantum order with the old epoch (`STALE`) — and
  `(X, 2)`'s seat, door (at its authored rest) and pilot unaffected; again with the old seat still held at the destroy
  (retirement releases it; the same actor claims `(X, 2)`'s seat at once). **Stale placement references in one
  session** (review r5, finding 1): `X` destroyed and re-created **without a restart**, then the first placement's
  reference sent to `/sim/ship/destroy` (409) and its held teardown callback delivered by a test hook — neither
  submits a command (the queue's stale-placement count + 1, no command event), and the second placement of `X` stays
  live and registered.
- **Restart** (one game instance): `/sim/restart` with `(X, 1)`'s seat held: the close's status `UC_OK`, the seat released
  by detach, the registrar alive, the new session's `(X, 1)` registered under a **larger** handle, the claim granted at
  once, an old-handle claim from the stale cache denied; with the seat's lease expired before the close, the same.
  **Old-session work after the replacement is live** (finding 2): a destroy of `(X, 1)` and a demand for `(X, 1)` made
  under the old session epoch and held by a test hook (a deferred teardown step and a queued demand) are delivered
  after the new `(X, 1)` is live and registered — both dropped at the queue (`stale_session_drops` + 2,
  `UCSIM_STALE_SESSION`), no command event in the new session's publications, the new `(X, 1)` still live with its seat
  and pilot unchanged; `/sim/ship/destroy` with the old placement reference → 409, nothing submitted. **A cancelled
  bundle open:** the scenario ended while its bundle is loading and a replacement requested — the late handle is closed
  on arrival (its status logged), never adopted, the replacement's open starts only after it, and the registrar shows
  exactly one attachment for the actor.
- **Legacy-to-strict replacement:** the legacy session's actor seated in a legacy seat at scenario start; the bundle
  session opens; the legacy seat is released at the strict attach and the actor claims a strict seat at once.
- **Overlapping sessions:** two PIE clients each place `(X, 1)`; each claims its own pilot seat; one retires while the
  other's seat stays held; an environment door still races to one winner; and **an RPC-created strict Golem beside the
  prepared fleet ship** (§3.7): the fleet ship's seat local in each client, the Garage record still one winner.
- **Lanes:** a reconciled quantum order at `k`, a demand at `k` and another order at `k + 1` admitted together, each
  receipt matched; one lost across a resync reported "outcome unknown" and reconciled from `UcQuantum`; the audit
  reporting zero bypasses. **Lane selection and classes** (finding 11), in `FUCLaneQueue`'s unit tests on header
  shapes, and end to end once the commands exist (whichever of WP-F7 PR 2 and WP-F8 PR 2 merges before F9 PR 1 adds its
  case here; otherwise that PR adds it): an aperture order (`UC_ENV_DOOR`, lane = its aperture id) admitted while an
  exclusive destroy holds the ship's lane closed — not held, its receipt matched; a `UC_WALK` with `Place` followed by
  ordinary movement samples — the `Place` kept as an order with its receipt matched, the samples latched after it; an
  unknown kind refused before submission.
- **Negative controls** (§5): the raw submit, the direct ABI grant submission, the forced legacy pose producer, the
  perturbed door and lift presentation (strict: no write-back, registrar values equal the control's; legacy: N5's
  correction and publication unchanged), secure and cargo sequencing from both starting states with a competing
  reopen, lift consequences on a shared gateway door, per-resource dispatch, the presentation-derived grant value; the
  audit counts equal while a dropped acknowledgement is outstanding and after its retry.
- **The ship-row archive test** (§7.1): the C2's, the Golem's and the Gladius's `UcShipResource` arrays from the
  production row builder, each length and per-kind total reported and ≤ 256.
- **A PIE pilot sequence** (replacing round 3's `/sim/record` test, now Part B's; finding 5), from published fields
  and fences only, each step after a **publication boundary** (review r6, finding 5: the registrar returns a claim's
  fence before the session applies its `UC_PILOT`, `session.rs:45–75`, `world.rs:647–660`, and the same actor
  re-claims, so a published holder equal to the actor may still describe the first claim):
  1. claim: the view `GRANTED`, `flight_ship`, `flight_epoch` = `e₁`; **wait for a publication** with
     `UcActuation.pilot` = the actor; a demand under `e₁` → `APPLIED`;
  2. release; **wait for a publication with `UcActuation.pilot` = 0**;
  3. re-claim (fence `e₂`); **wait for a later publication** (a tick after step 2's) with `UcActuation.pilot` = the
     actor; then a demand under `e₂` → `APPLIED` and one under `e₁` → `STALE`;
  4. release; **wait for the cleared holder** (`UcActuation.pilot` = 0) in a publication; then a demand under `e₂` →
     `STALE`.
  No test reads a pilot epoch the ABI does not publish (the seven-slot contract stays).
- **The one-session matrix and the legacy fixture** (finding 12): `sim-lifetime.ps1` passes with and without
  `-UCNoGrants` (one session and two workers per instance in both; under `-UCNoGrants` the grant session closed, the
  session unbound, a bundle scenario's ships created and destroyed with identity and no registration) and with
  `-UCNoSim` (none); the Scheduling gate (`sim-scheduling.ps1`) passes launched with `-UCSimToy` (finding 3). N5's
  two-client scenario gate runs on `c2_hangar`'s valid prepared record with `-UCSessionMode=Legacy` and races one
  shared pilot seat to one winner, before and after WP-F8 PR 1 (finding 9: no record is edited). **Strict rules on a
  prepared scenario** run on `phase1_route`, bundle-backed both before and after WP-F8: a bundle session, the fleet ship
  local in each client per §3.7, the Garage record one winner. Where WP-F8 requires a bundle, a record without one stays
  a validation refusal (`FUCPrepared::Problem`), asserted as such.
- **Teardown gates under the process-lifetime registrar** (review r5, finding 11): the two PIE gates that waited for
  `RegistrarToken() == 0` (`UCGrantPIETests.cpp:450`, `:1412`) instead assert, after PIE ends, zero registrar users
  (attachments), zero live sessions and joined `ucsim` workers, **with the original registrar token still live**; the
  registrar's destruction is checked at module shutdown (a module-shutdown test, or the editor's exit log line).
- **Close status** and a terminal session error failing grants closed.
- **Bundle:** a wrong digest, a missing file and a missing required section each refuse the scenario by code; the load
  off the game thread; private bytes with one and two PIE clients reported.

## 10. Register rows (Part A; `docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
| --- | --- | --- |
| Registrar lifetime | one per game process, created at module start (or first use) and destroyed at module shutdown; request counters for its lifetime | **Declared** (WP-F9 §2.1) |
| Incarnation handles | `h → (attachment, ship, generation)`, handles 1 … 2⁴⁰ − 1, never reissued; kinds `UC_SHIP_SEAT`/`DOOR`/`LIFT` (9–11 by the first-merge rule), ids `(h << 24) \| index`, `index < 2²⁴`; zero rows allowed; flight control `ShipFlight(h)` | **Declared** (WP-F9 §4.1; the requirement is WP-F1 §6's) |
| Authority by attachment mode | strict sessions read only handles, no floor, coalesce by `(ship, generation)`, no pilot transition before registration; legacy unchanged | **Declared** (WP-F9 §4.2; amends WP-F4 §3's mechanism) |
| Strict attachments | opened only by `create_strict_with_pack` (a bound `uc_create_with_pack` stays legacy); `UC_SEAT`, `UC_LIFT`, `UC_POSE` refused; own handles and exact registered rows only, no on-demand ship lease rows; shared `UC_PAD`, `UC_GARAGE`, `UC_DOOR`; environment lifts local; legacy `UC_SEAT`/`UC_LIFT` leases of the attaching actor released at the strict attach | **Declared** (WP-F9 §4.1, §4.3) |
| No presentation write-back | a strict registrar write's value and trigger come only from an input, an accepted order or registrar state; rendered state only presents or vetoes (the call-site inventory in §5); strict door writes carry the ordered target only, no correction; toggles, secure and cargo sequencing from the registrar snapshot (lock at the observed epoch when closed and unlocked, at the close's terminal epoch otherwise); lift playback retries and emitted consequences presentation-only; strict lift values the holder's calls only, no runtime publication, release on input or expiry only; failures reported locally; legacy unchanged | **Declared** (WP-F9 §5) |
| Per-resource arbiter | the arbiter chosen per key (`SCGrants::For(actor, kind)`) at every claim, write, authority check, renewal, release and cleanup | **Declared** (WP-F9 §5) |
| Placement tokens | a per-session counter per placement attempt, never reused in the session; carried by every teardown step and callback; stale tokens resolve to nothing | **Declared** (WP-F9 §3.5) |
| Strict corpus fixture | a privately stepped offline strict fixture on the production registrar paths, reached through the feature-gated public wrapper `ucsim::fixtures::open_strict_offline`; not in the shipped library or `UcApi` | **Declared** (WP-F9 §4.3) |
| Admission audit | the library's own first-admission counts (`admitted_counts`: the session's commands, the attachment's grants) equal at every frame to the game's audit sets, keyed by request id and filled on the first `UC_ACCEPTED` return before acknowledgement handling | **Declared** (WP-F9 §5) |
| Session epoch | a process-wide counter per session open; every request, deferred step, placement reference and background open carries it; checked before submission | **Declared** (WP-F9 §2.2, §2.3) |
| Admission retry | `UC_LATE` retargeted after the lane's earlier commands; `UC_FULL` retried on later frames; a create unadmitted after 600 ticks fails its placement, a destroy keeps trying | **Declared** (WP-F9 §3.2) |
| Retirement and detach | ownership and liveness checked first, absent a no-op; release and remove everything under the handle at once; detach retires a strict attachment's handles; poisoned → `UC_POISONED` and fail closed | **Declared** (WP-F9 §4.4–§4.5) |
| Incarnation caps | 65,536 live handles, 65,536 rows per registrar (`UC_FULL`); 256 rows per registration (`UC_INVALID`) | **Declared** (WP-F9 §4.7, §7.1) |
| Lane classes | the lane from the submitted header's entity; exclusive (create, pad spawn, destroy: last on the lane, alone from the admission attempt until resolved), reconciled (orders, `UC_WALK` with an action included), latched (demands, `UC_WALK` without an action), ordered toy and test commands (`UC_THRUST`, `UC_CLAIM`, `UC_RELEASE`: never coalesced); unknown kinds refused | **Declared** (WP-F9 §3.2; amends WP-F1 §6) |
| Requested ids | the player's fleet ship `FleetShipId("you", class)`; other placements `Id("placement", "<scenario>/<id>")`; ad hoc 64 CSPRNG bits, at most 4 draws; reserved across producers until `Gone` | **Declared** (WP-F9 §3.1) |
| Unknown create outcomes | impossible in a working session; a broken invariant or terminal error closes the session fail-closed | **Declared** (WP-F9 §3.4; meets WP-F1 §6) |
| Transitional local ships | in a bundle session before PR 2, Unreal-placed ships are local for seats, doors and lifts; Garage records and pads shared | **Declared** (WP-F9 §3.7) |
| Session seed | `toy_config.seed` | **Declared** (WP-F9 §2.3) |
| One-session matrix | one session per instance with and without `-UCNoGrants` (unbound without a registrar), none under `-UCNoSim`; the Scheduling gate under `-UCSimToy`; `-UCSessionMode=Legacy` as a test fixture | **Declared** (WP-F9 §2.2) |
| Unbound environment row | an environment section no world frame binds: `UcContentItem.frame` 0 | **Declared** (WP-F9 §2.4, §7.2) |

The command log's row moved to Part B with the log (§18.1, §22).

F9 copies no Orrery code or constant and adds no rounding row to the rules.

## 11. What stays Declared (Part A)

| Item | § | Trigger | Consequence | Test |
| --- | --- | --- | --- | --- |
| Seed = `toy_config.seed` | 2.3 | a rule that draws randomness on the route | every session of a build draws the same stream | logged; replay uses it |
| Ad hoc ids random, 4 draws | 3.1 | a fourth collision | the placement fails with a message | forced collision |
| Fail closed on a broken identity invariant | 3.4 | a defect | the session closes and the scenario must restart | §9 |
| Reconciled orders | 3.2 | an order's receipt lost across a resync | "outcome unknown"; the state rows decide | §9 |
| Transitional local ships | 3.7 | two PIE clients on `phase1_route` before PR 2 | their fleet ships' seats, doors and lifts are not arbitrated | §9 |
| Per-session ship resources | 4.6 | two PIE clients placing the same fleet ship | each has its own seats and flight control; Phase 2 shares them | §9 |
| Legacy seats released at the strict attach | 4.3 | a player seated in a legacy session at scenario start | the player stands | §9 |
| Retirement releases held ship leases at once | 4.4 | teardown with a seat still held; a session close | the holder stands; its later fresh release is denied with the actor's current pose (walking, or seated in the replacement); an exact retry keeps its original terminal | §9 |
| Poisoned registrar fails the instance closed | 4.5 | a panic inside the registrar | no replacement session until the process restarts | §9 |
| 256 rows per registration | 7.1 | a ship with more seats, doors and lifts | its placement fails by name | §9 |
| Pilot flag from the prepared seat role, joined on the full pose id | 4.1 | a `Seat` pose no route matches; a route matching no pose or two routes one pose | the unmatched pose gets a row with pilot 0, reported; the others fail the registration by name | §9 |
| Strict doors keep the accepted target | 5 | a door whose presentation cannot take a granted order | the registrar and the shown door differ until the door can present it; reported locally, never written back | §9 |
| Environment lifts local in bundle sessions | 4.3, 5 | an environment lift on a bundle scenario with two PIE clients | its calls are not arbitrated until WP-F8 Part B | `UC_LIFT` refused for a strict actor; per-resource dispatch on one environment actor: its lift immediate, its door shared (§5's control, §9) |
| Strict lift release on input or expiry | 5 | a holder who stops calling while the carriage idles | the lift stays held until the holder releases it or `TTL_TICKS` after its last call | §9 |
| Retirement retried on `UC_BUSY` | 3.4 | registrar contention after a proven destroy | the placement stays `Retiring` with its reservation until retirement succeeds | §9 |
| Create admission bound 600 ticks | 3.2 | a host queue or lane table full for 10 s | the placement fails by name, nothing created | §9 |
| Legacy fixture switch | 2.2 | N5's two-client gate on a scenario with a bundle | the gate runs legacy by switch; strict rules run separately | §9 |

## 12. Contracts Part A amends (PR 1)

| Document | Change |
| --- | --- |
| `WP-F0-phase1-plan.md` row F9 | scope adds `crates/ucsim` (registrar, session, the strict open, slots), `uc-rules/src/grants.rs` (handles, ship kinds, exact rows, strict attachments, retirement, detach, the switch, the admitted counts) and `game/…/Private/Sim/` (one session, session epochs, placement tokens, ledger, queue), `SCBridge` (per-resource arbiter choice, strict door and lift paths) beside `Private/Flight/`; the command log and `/sim/record` in PR 2; Part B's dependencies on WP-F7 Part A and WP-F8 PR 2; the exit wording unchanged |
| `WP-F1-entity-registry.md` §6 | the three-class lane rule, lanes from the submitted header, replaces "one outstanding request per lane" (§3.2); the identity items marked done with RPC-created ships |
| `WP-F4-flight-rules.md` §3 ("Trusted input") | strict sessions read `ShipFlight(h)` only, no floor, `(ship, generation)` coalescing, no transition before registration; legacy unchanged |
| `WP-N5-fenced-grants.md` (N5a contract, "Persistent keys", Integrations) | the process-lifetime registrar; handles, ship kinds and exact rows; strict attachments opened only by `create_strict_with_pack` (no `UC_POSE`, no presentation write-back: door corrections and lift publication legacy-only), the legacy-to-strict switch, retirement and detach with the delayed-caller views, the admitted counts, the arbiter chosen per resource, strict toggles, lock sequencing and lift release from registrar state and accepted orders; the transitional local ships and environment lifts in bundle scenarios; the one-session matrix and `-UCSessionMode=Legacy` for the scenario gate; legacy sessions unchanged |
| `docs/04-persistent-universe.md` §3, §4 | one bound session per game instance; two capabilities (the third reserved for Part B), seven slots, three resource kinds and two records with the merge-order rule; `uc_stop`'s `UC_POISONED`; §10's rows |
| `game/scripts/rpc/sim-lifetime.ps1`, `sim-scheduling.ps1` | one session per instance with and without `-UCNoGrants`; the Scheduling gate launched with `-UCSimToy` (§2.2) |
| `UCGrantPIETests.cpp` teardown gates | zero registrar users, zero sessions, joined workers with the token still live; destruction at module shutdown (§9) |

# Part B — reserved design (PRs 2–4), re-reviewed before PR 2

Part B stays as written below, with review r3's open findings and review r4's findings 4, 5 and 7 (the command log,
moved here from Part A as §18.1) listed against it (§23). It is re-reviewed after Part A has merged and after WP-F7
Part A and WP-F8 PR 2, against what they built. Section references inside Part B point to Part A (§2–§7) or to Part B
(§13–§23).

## 13. Placements on pads (PR 2)

- **Scenario placements** (`placements`, WP-F10 §3): each spawned by `UC_PAD_SPAWN` (WP-F7 §7.3), an exclusive request
  (§3.2), after the game holds the pad's grant: claim `UC_PAD` with the pad's resource id (§7.2 kind 3), wait for `UcPad`
  to show this actor at the granted epoch, then submit with `pad_epoch`, `content` = the vehicle ordinal, §3.1's
  requested id and `facing` 0 (Declared). The lease is released once the receipt is in, unless the ship stays under
  grant (the Garage). Refusals are WP-F7's codes 1–13, by name. This replaces §3.7's transitional policy.
- **The primary vehicle of a scenario without placements** (once WP-F8 PR 1 gives it a bundle): the start
  environment's usable pads; exactly one → spawn there; otherwise refused naming the pads, unless the definition names
  one in a new optional `player.vehicle_pad` (amends WP-F10 §2).
- **The Garage** places by `UC_PAD_SPAWN` on the bay's pad under its pad grant; its bay occupant is `UcPad.occupant`;
  store is §3.5's teardown under the fleet fence.
- **`/ship/spawn` and cargo extras** become §3.6's creates at the poses their definitions give, converted once into the
  environment's content frame; a create inside a pad volume is `IN_PAD_VOLUME`, a failed placement.
- **The resting pose** is WP-F7's `landing::rest`, inside `UC_PAD_SPAWN`; the game computes no ship pose.

## 14. Input becomes commands (PR 2)

### 14.1 The live sampling policy (`UC_DEMAND`)

- **Who.** Only while the local player is seated in a pilot seat of a stamped incarnation and holds its flight control
  (`ShipFlight(h)` through the seat grant): `pilot` = the session's actor, `flight_epoch` = the grant's epoch, header
  subject `(id, generation)`, frame and frame epoch zero (WP-F4 §3).
- **Cadence.** At the sample hook, one demand per frame in which `NextTargetTick()` has advanced, targeting that tick,
  from the input sampled in that frame (`sample_ns` = the frame's sample time); at most one per tick.
- **Hold.** `H = clamp(2 × the ticks the previous frame spanned, 6, 30)` ticks (Declared). A stall longer than `H`
  lapses the demand to zero and the reference model brakes towards rest; the HUD shows the lapse.
- **Mapping.** Each axis a signed fraction in `[−1, 1]` after the binding's dead zone and curve; the demand
  `round(fraction × 10⁶)` ppm. Modes: SCM, boost (held), precision (toggled); precision `round(fraction × P × 60,000)`
  v-units with `P` = 1,000 mm/s at full deflection (Declared).

### 14.2 The scripted test transport (deterministic, separate from §14.1)

`/sim/flight/intent` takes a tick-addressed intent log; the transport submits every command for tick `k` with
`target_tick = k` at least `L` = 60 ticks ahead (a comparison input), in a fixed order, with `sample_ns` = 0; demands
and reconciled orders on one lane interleave; exclusive requests stay outside the compared window; any `UC_LATE` fails
the run; registrar-dependent steps happen outside the window (renewals log no command).

### 14.3 Quantum, landing and doors

- **Quantum orders**: reconciled on the ship's lane (§3.2); outcomes from the matched receipt (`APPLIED`, or WP-F6
  §4.4's code name), state from `UcQuantum`; a lost receipt "outcome unknown", nothing resubmitted.
- **Landing request**: claims the selected pad's grant (by default the nearest usable pad, from §7.2's pad pose and
  `UcPad`), renews it while held and releases it after touchdown or on cancel.
- **Hangar door**: `UC_ENV_DOOR` for the selected aperture, reconciled from `UcFrameAperture`.
- **Bindings**: a code table in the game module, active only while piloting; F9 never writes `*/Config/DefaultInput.ini`.

## 15. Presentation from publications (PR 2)

- **What is read:** every publication since the cursor at the highest tier the game was compiled for; a 64-tick history
  (Declared; WP-F8 B3's link history) of frames, motions, orientations, epochs, generations, actuations and quantum
  rows, dropped at a resync.
- **Time:** ticks at the scheduler's deadlines (`DeadlineOf(k)`); display time = the frame's sample time minus `D` = one
  tick (Declared); extrapolation by the newest exact velocities for at most `E` = 2 ticks; `uc.Present.DelayTicks` 0–2.
- **Poses:** tick instants exact by §16.2's arithmetic; between ticks, position linear in the anchor frame and
  orientation slerp; spinning frames likewise. **Across a canonical reframe** each tick is converted with its own frames
  and the crossing tick is blended like any other (Declared: no snap); the carry error is bounded by the links' bound
  (WP-F3 §6; WP-F5 §2.4, about 2.8 mm at Hurston's grid) and checked only by a white-box test. A lifetime break is never
  interpolated. An anchor change at a crossing converts both ends into the new anchor.
- **Ship actors** posed at the interpolated pose; pack millimetres ÷ 10 = centimetres on the same axes. The
  ship-driver extension point (`plugins/SCBridge/Source/SCBridge/Public/SCShipDriver.h`, new) keeps the viewer's placement
  paths off a driven ship; the viewer registers no driver.
- **Thrusters (WP-M4)** from `UcActuation.applied` only: per emitter a thrust direction `d` from its mount's plume and a
  lever `r` from the pivot (Declared); `s = clamp(max(0, d · a) + max(0, n̂ · α), 0, 1)`, `n̂ = (r × d) ÷ |r × d|` (zero
  below a lever threshold); `User.SC.Strength = Strength.X + s (Strength.Y − Strength.X)`, idle below a strength
  threshold; authored afterburners in boost.
- **Gear** always deployed; content-frame apertures posed from `UcFrameAperture.open`; ship doors and lifts through the
  registrar under handle ids until WP-F8 PR 4 maps them.

## 16. Unreal's origin follows the player's frame (PR 3)

### 16.1 The anchor

The player (the walker once WP-F8 PR 4 creates one, else the seated ship, else the primary vehicle); the anchor frame
`A` = the nearest content frame of the player's frame chain (ship frames skipped), changed only on a committed frame
change; Unreal's axes = `A`'s; the offset `o` a point of `A` in whole metres.

### 16.2 The arithmetic

- **Inputs, exact:** an entity's position in s-units (`UcMotion`), content frames' translations from §7.2, ship frames'
  from their ships, orientations as `i32` quaternions at 2³⁰.
- **Matrices are the rules':** WP-F4 row 5 computed exactly as the rules do (64-bit numerators, 128-bit division, half
  away).
- **Descendants of `A`:** the rules' up-carry (WP-F4 row 9), innermost first in 256-bit, with `(T₁ − o)` formed exactly
  in `i128` at the top link; then one binary64 conversion (exact below 2⁵³ s-units) and a division by 36,000,000 to
  centimetres.
- **Other frames:** reserved; review r3's finding 14 (§23) requires a procedure that matches `World::carry` with a large
  `o` below a rounded link, a per-link error bound and a qualified placement claim. (200 km is 7.2 × 10¹⁴ s-units.)

### 16.3 Rebasing, environments, the sun

- Rebase when the player is farther than 10 km from `o` (Declared); translation-only changes shift levels with
  `ULevel::ApplyWorldOffset` (verified on the fork first); an anchor change that rotates the axes re-poses each loaded
  level (a measured hitch).
- Every environment of the record streamed at scenario start, at `U(A ← F) · level_from_authored⁻¹`; the terrain level at
  its recorded frame; levels on a moving relative frame hidden and counted (Declared); visibility 200 km (Declared);
  single-environment runs for the gate; `UCPresent::ToWorld`/`ToCanonical` for the contact gate and WP-F10's gateway
  witness.
- An environment's directional light oriented from the star frame every frame, made movable if needed (Declared).

## 17. The HUD (PR 3)

Our own design, in the game module (`Private/UI/Flight/`), a `USTRUCT` view model refreshed once per publication, reading
only publications, §2.4's content answers and the local input state: flight (speed in the parent frame, mode, pilot and
flight-control state, demanded and applied bars, a lapsed demand), environment (frame name, altitude above the nearest
body from its reference radius, inside the atmosphere), quantum (state, spool, target, calibration, flags, travelled and
total distance, time to arrival, cooldown, the last order's outcome), landing (the selected pad, its grant, `UcLanding`,
hangar doors). Layout and content subject to the owner (§24). `/sim` routes for the in-game route: `ship/create`,
`ship/destroy`, `ships`, `pad/claim`, `pad/release`, `pad/spawn`, `env_door`, `flight/intent`, `quantum`, `content`,
`present`, and `record` (§18.1).

## 18. Presentation independence (PR 2, extended in PR 3)

One intent log through §14.2's transport, run at 60 and 30 fps, with collision and interpolation off, and with `D` = 0
and 2, gives the same recorded command log (§18.1) and state hash at every tick of the window; a test-only presentation
leak into a demand makes the runs diverge, the first differing tick and command named.

### 18.1 The command log at the host (`/sim/record`; `UC_CAP_LOG`) — moved from Part A in round 4

Round 3's design, kept as written and **reserved**: review r4's findings 4, 5 and 7 (§23) change it before PR 2. It is
implemented by the first PR that consumes it (PR 2, for the independence test; WP-F7 B-2 and WP-F8 r5-20 use it too).
Publications carry a system command only as an event without its payload, so replay needs the commands themselves:
- **The host records every executed command** — caller commands and system commands (`UC_PILOT`; `UC_PAD_LEASE` when
  WP-F7 lands) — as its 176 bytes, in execution order, with the tick and a log sequence number, in a ring the caller
  enables per session (`log_control(session, capacity)`; disabled by default). Receipts and state hashes come from the
  publications, which the game records beside the log.
- **`log_read(session, since, out, capacity, count, next)`** copies entries in order from sequence `since`. If the ring
  has overwritten entries the caller has not read, the call returns `UC_RESYNC` with `next` at the oldest retained entry
  (and a zero `count`): a **recording gap**, which marks the recording invalid (`/sim/record` reports it).
- **`/sim/record`** writes a recording: bundle digest, rules identity, seed, the session's initial tick and state hash,
  every log entry, every publication's receipts, events and state hash, and any gap.
- **Replay.** A recording is replayed in an unbound offline session on the same bundle through a test-only `ucsim`
  injection that places each command at its recorded execution position (the facility WP-F7 §23 B-2 describes; whichever
  package lands first owns it, and the other uses it). Equal receipts, events and every tick's state hash, or the first
  difference named.

| Slot (Part B; allocated when its PR merges, §Numbering) | Contract |
| --- | --- |
| `log_control(session, capacity u32) → u32` | enables the log with a ring of `capacity` entries (1 to 1,048,576; 0 disables and frees it); changing it clears the ring |
| `log_read(session, since u64, out *UcLogEntry, capacity u32, count *u32, next *u64) → u32` | as above; `UC_NO_DATA` when nothing newer; `UC_RESYNC` on a gap |

`UcLogEntry` (200 bytes): `size u32`, `version u32`, `seq u64`, `tick u64`, `command UcCommand` (176). Its array rule is
open (§23, item r4-7). `UC_CAP_LOG` = 8,388,608 is advertised by that PR. The register row "Command log" (host-recorded
commands, an opt-in ring of 1 to 1,048,576 entries, gaps reported) is re-registered with it (§22).

## 19. Measurement (PR 4)

- **Bridge cost ≤ 1 ms p99 (F0):** F9's game-thread work in the hooks and its submissions, per producer, over a scripted
  10-minute segment of `phase1_route` in a standalone Development game; engine transform propagation, effects, the sun
  and rebases reported beside it.
- **Frame time against the N4 control (recorded):** moving runs between controls frozen at the same flight's poses (A B
  A), outward views; wall, game, render and GPU p99 beside N4's +20.1–22.1 % (terrain) and +7.7 % (space).
- **Latency (live input only):** `/sim/flight/input` drives §14.1; from a demand's real sample time to the end of the first
  frame showing its effect, `D` counted once; the scripted lead reported apart.

## 20. The flight-feel session at 60 Hz (PR 4; owner)

- **Ships and places:** the Golem (`phase1_route`) and the Gladius (a new scenario `feel_gladius`, and `feel_golem` for
  gravity, on a usable pad of the Lorville XL top hangar chosen by landing-area GUID). **Manoeuvres:** hover in Hurston's
  gravity, slow docking in precision mode, boost, a hard turn, in vacuum and in atmosphere. **Variants**, unnamed to the
  owner: `D` = 1 (default), 2, and 0 with extrapolation; they vary presentation only. **Recorded:** command logs
  (§18.1) and hashes, §19's series, the owner's verdicts in the owner's words. A scripted baseline first.
- **Recording the outcome.** No variant changes the tick rate, so nothing here attributes feel to it.

  | Owner's assessment | Register row "60 Hz tick" | F0 |
  | --- | --- | --- |
  | Acceptable at the default | **adopt**, "flight feel at 60 Hz assessed acceptable by the owner on the Golem and the Gladius (WP-F9, date)" | condition met |
  | Acceptable only with another variant | **adopt**, with that variant as F9's default, the assessment recorded | met |
  | Not acceptable, or inconclusive | **open**, the assessment recorded, until a controlled experiment that varies the tick rate itself or an explicit owner decision | stays open |

## 21. Tests and exits (Part B, reserved)

- **PR 2:** placement on pads (the migrated Golem by `UC_PAD_SPAWN` under its grant, a stale `pad_epoch`, `IN_PAD_VOLUME`,
  two C2 placements with distinct ids, the Garage retrieving, storing and refusing the pilot placement's fleet ship, the
  world-less rule, Part A's identity cases on the pad path); the live input policy at 60–8 fps; the scripted transport;
  presentation against exact references, crossings in a white-box session; thrusters; the seam's exit with a
  substitute-model publication stream through the presenter and the thruster mapping; independence and its leak control;
  the command log and `/sim/record` (§18.1) with §23's r4 items 4, 5 and 7 tested as their directions state.
- **PR 3:** anchor changes and rebases; every pad within 2 cm and 0.1° with the anchor at the station, L1 and Lorville;
  cross-subtree placement against an oracle; moving relative frames hidden; the contact gate through `ToWorld` with the
  anchor far away; the HUD view model, including the substitute-model stream; every route with a high-bit id.
- **PR 4:** the trip flyable in PIE by the scripted pilot; bridge ≤ 1 ms p99; frame time against the N4 control; latency;
  the flight-feel session and the 60 Hz row; Part A's identity re-run on the pad path; the packaged-content check (§23,
  item 17).

## 22. Register rows and Declared items (Part B, reserved)

Reserved with the design and re-registered after its re-review: pad-placement facing 0; the world-less rule and
`player.vehicle_pad`; the adaptive hold; precision 1,000 mm/s; the scripted lead 60 ticks; `D` = 1 and `E` = 2; the
64-tick history; the crossing blend; the anchor rule and arithmetic; the 10 km rebase; 200 km visibility and hidden
moving-frame levels; the sun from the star frame; the thruster mapping and its two thresholds; the bridge-cost
measurement; the 60 Hz row's outcome; the command log (§18.1: its ring bounds, its replayable start and its entry
layout, as §23's r4 items settle them).

## 23. Part B: open items (reviews r3 and r4), to resolve at its re-review

| # | Finding | Intended direction |
| --- | --- | --- |
| r4-4 (Astra r4, P1) | a recording can lose its starting state or publication history without overrunning the command ring: enabling `/sim/record` after a ship exists leaves a start offline replay cannot rebuild, and a stall longer than the 32-publication history loses receipts and hashes while the log ring is intact (a fresh cursor returns the latest baseline, `host.rs:244`); live and bound checkpoints are refused (`lib.rs:725`) | **a replayable start:** the log is armed **before tick 0** of the session — `log_control` accepted only on a session that has executed no tick (else `UC_INVALID`), so a recording always starts from the bundle's empty registry, its config and seed; `/sim/record` is therefore a session-open option, never enabled late (a late request is refused by name). **Contiguous through a pinned end:** the recording pins its final publication serial at stop; it is valid only if publication serials are contiguous from tick 0 to that serial and log sequences contiguous through the commands executed by it — any publication resync (the 32-publication history passed) is a gap like a ring overrun, and the recording is marked invalid. Tests: a late enable refused; an idle stall past the publication history with no command-ring overwrite → invalid (the gap named by serial); disabling or resizing the ring during a capture → invalid (and resizing refused after tick 0, by the same rule) |
| r4-5 (Astra r4, P1) | executed command bytes do not cover every replayed outcome: a live `UC_THRUST` expires at execution (`STALE`, no command event, `host.rs:342`) and the offline host has no wall-clock expiry; stop publishes `CANCELLED` for admitted commands that never executed (`host.rs:412`); a command admitted first for tick 60 executes after one admitted later for tick 11, so execution order loses the pending queue and admission watermarks a checkpoint between them needs | **record admissions, not only executions:** each caller admission with its admission order, admission tick and target tick (the bytes as admitted, with the disposition), system commands at their execution positions as now, and **outcome annotations** the offline host cannot derive — a live expiry (`STALE` by wall clock) and a stop's cancellation — applied by the replay injection at the recorded position; the replay reconstructs the pending queue and the per-lane watermarks at any tick. Tests: a `UC_THRUST` expired at execution, a stop with admitted unexecuted commands (`CANCELLED`), and the tick-60 / tick-11 admission order with an offline checkpoint and restore between ticks 11 and 60 — each replayed equal — before the format is declared sufficient for WP-F7 B-2 and WP-F8 r5-20 |
| r4-7 (Astra r4, P2) | `log_read` takes a plain `UcLogEntry*` without a stride while each element follows the output-prefix rule, so caller and library can disagree where the second element starts (WP-F1's plain arrays are frozen for the major, `WP-F1-entity-registry.md:301`) | **`UcLogEntry` frozen at 200 bytes for v3** as a plain output array (`size` exactly 200, no prefix rule; a later version adds a new call), or, if a growth path is wanted, an explicit `stride` argument validated as WP-F1's publication arrays (a multiple of 8, at least 200). Specified with it: the initial `since` (0 = the first entry, seq 1), the `next` after a partial read (the seq after the last entry written), and the cursor after a ring reset (`log_control` changing capacity: `UC_RESYNC` with `next` at the new ring's first entry). Tests: two entries with guard bytes around and between them; a partial read's `next`; a read across a reset |
| 10 (part) | the HUD cannot select the nearest usable pad from canonical data | Part A fixes the pad record's frame-local pose (§7.2); PR 2 fills kind 3 from WP-F7's content and the HUD selects by that pose and `UcPad`; test two usable pads in one environment |
| 11 | the deterministic window and the full route need different grant schedules; live setup resolves on frame-rate-dependent ticks | the independence test starts from a recorded initial tick and state with fixed ids and a bounded submission window within the host's 128-command capacity; the route compares its recorded live run (§18.1) against replay, or uses a tick-addressed grant transport; the migrated-Golem exit depends on WP-F8 PR 2 and the bot comparison on WP-F7 Part B's witness and replay facility |
| 12 | live demand backpressure can close the session or revive stale input | coalesce unadmitted live demands (newest wins), drop a sample older than its hold, handle admission dispositions (`UC_LATE`, `UC_FULL`) apart from terminal session errors; test an input change during contention; condition the lapse test on the previous frame's hold |
| 13 | the crossing-error proof uses the wrong instant for a command reframe | keep the blend; instrument the actual carry instant per stage (stage 1 with `q(k − 1)`, stage 6 and arrivals with `q(k)`); bound only the quantity measured there; tests with a stage-1 reframe on a spinning link and a tick with several membership changes |
| 14 | common-ancestor subtraction does not establish the 2 cm guarantee | compare against `World::carry` with a large nonzero `o` below a rounded link; propagate the per-link error including `(I − RᵀR) o`, or carry `p` down into `A` as the rules do; qualify the 2 cm claim by the resulting bound; 200 km = 7.2 × 10¹⁴ s-units |
| 15 | a mapped hangar door has two authorities | bind each prepared door to its content aperture by the pack's aperture id; a mapped door uses `UC_ENV_DOOR` and `UcFrameAperture` only, an unmapped one keeps the registrar path; test a denied close through the real interaction and reconciliation hooks, checking the rendered door and canonical collision |
| 16 | latency and bridge metrics can pass without measuring the claimed work | tag each presented frame with its contributing publication ticks; latency to the first frame that incorporates the applied demand; the 1 ms gate times the sim and grant latch and sample together once per frame, recovery and out-of-hook submissions included |
| 17 | the packaged-content exit does not verify its staging rule | stage only the bundle file the selected record names, verify its digest and the staged manifest, and build a non-editor Development game target (no package); prep stays in the editor module, the driver interface in SCBridge, the session in the game's Runtime module |
| 18 (part) | thruster thresholds unregistered; tests from input rather than applied vectors | register both 1 % thresholds and test their boundaries; test emitter selection from a known published applied vector, including a canted manoeuvring emitter and a zero lever |

## 24. Owner questions

1. **Input bindings and devices** (Part B): mouse as virtual joystick or relative; keys for strafe, vertical, roll,
   boost, precision, quantum, landing request and hangar door; gamepad or HOTAS in Phase 1. *Recommendation:* virtual
   joystick, WASD, Space/Ctrl, Q/E, Shift boost, a precision toggle, B quantum panel, N landing request; gamepad later.
2. **The flight-feel session** (Part B): when, where (Lorville and Green Glade), cockpit or chase camera.
   *Recommendation:* both places, cockpit first, variants unnamed, the Golem then the Gladius.
3. **Latency over smoothness** (Part B): may the default become extrapolation if the 16.7 ms delay is felt?
   *Recommendation:* decide from the session.
4. **The HUD** (Part B): content as §17 and a minimal layout? *Recommendation:* yes, reviewed in the session.

None of them blocks Part A.

## 25. Out of scope

- Quantum travel effects and the quantum section's `VFX*` / `ShaderNode*` velocities, Mach cones, vapour trails,
  camera effects, flight sound.
- Hurston beyond the terrain patch, atmosphere rendering, the star's disc.
- Walking presentation, the observer and the sample stream (WP-F8 Part B).
- Other actors' ships and avatars (Phase 2); shared incarnations across sessions (WP-F8's Phase 2 follow-up).
- Non-canonical local prediction of the own ship; a tick-rate experiment (only if the owner decides, §20).
- Streaming environments by distance; gear retraction; the Garage's elevators; packaging (on request only).

## Design review

**The whole-brief review of Part A is closed after round 5** (coordinator, 2026-12-03). Design issues found while
implementing PR 1 are answered in that PR, with this brief updated in that same PR. The next review round only confirms
the round-5 answers. Part B (§13–§23) is re-reviewed later, when Part A has merged and after WP-F7 Part A and WP-F8
PR 2. Round 6 was that confirmation; brief revision r7 answers it and is the last brief-only edit of Part A. PR 1's
code review takes over from here.

Rounds 1 and 2 refer to the brief's section numbers before the Part A / Part B split.

| Round | Reviewer | Findings | Outcome |
| --- | --- | --- | --- |
| 1 | Terra (`out/review/f9-brief-terra1.md`) | 13 (6 P1, 7 P2); verdict revise | Revised (r2), each finding checked against the code at `0616667` and answered by a design change. **1** incarnation keys now include the registrar's **attachment serial** (minted at attach, never reused per registrar), so a restarted session's `(X, 1)` and a concurrent PIE session's `(X, 1)` have different keys; registration, strict actors and retirement are scoped to the caller's attachment (one session cannot retire another's); shared races stay explicit (pads, Garage records, environment doors, legacy sessions); restart, overlapping-session and delayed-operation tests (§3.6, §13 PR 1). **2** confirmed: `Grants::release` (and expiry through it), `renew` and `record` index `self.seats[&id]`; retirement now denies new claims at once but keeps the seat metadata until the release or expiry has cleared the pose and flight control; tests for release and for expiry (§3.6). **3** ids reserved across all producers; ownership only from a matched receipt; an unknown outcome is `Unresolved`, kept reserved and never destroyed; a test with a pre-existing live id (§3.1, §3.4). **4** PR 1 made independent of WP-F7: its pre-F7 contract (only RPC ships get identity, no pad kind, no pad ids or `IN_PAD_VOLUME`), the pad kind and every pad test moved to PR 2 (Deliverables, §9.2, §13). **5** the deterministic tick-addressed scripted transport (lead, batch order, `sample_ns` 0, grants outside the window, stalls) separated from the live sampling policy, which is tested on its own at 60–8 fps with an adaptive hold (§4.1, §4.2). **6** §6.2 specifies the arithmetic: the rules' row-5 matrices in 128-bit integers, the row-9 up-carry innermost first in 256-bit, the whole-metre offset subtracted exactly before any binary64; a canonical reframe's carry error is shown as a declared, logged snap; tests against 256-bit oracles at large rotated offsets and at the Hurston and arrival crossings (§5.3, §6.2). **7** levels whose transform relative to the anchor changes with time are hidden and counted (none on the route), constant ones posed per anchor change, the sun updated per frame as a movable light; a synthetic test (§6.4, §6.5). **8** only the player's fleet ship uses `FleetShipId`; other placements get stable per-placement ids; Garage conflicts refused through the reservation; repeated-class and Garage tests (§3.1). **9** WP-F7's merge-order rule: fixed bits, slots and record versions allocated at first merge with both outcomes stated; callers check capability and table size; common validation and the FP-mode no-output rule for every slot; old/new client tests (§Numbering, §9). **10** ids through a sized `content_id` copy; no new admission limit (§9.2). **11** the 30 Hz variant removed; the owner's assessment recorded; no attribution to the tick rate; inconclusive stays open until a controlled experiment or an owner decision (§12). **12** PR boundaries: the HUD's substitute-model half in PR 3, F1 §6 marked done per PR, deferred items named (§13, §16). **13** the lane queue is the only submission path (session submit private), typed canonical provenance, a run-time audit of command events, and two negative controls (§8) |
| 2 | Terra (`out/review/f9-brief-terra2.md`) | 11 (4 P1, 6 P2, 1 P3); verdict revise | Revised (r3), each finding checked against the code at `0616667` (`session.rs:52–74`, `host.rs:293–299`, `grants.rs:232`, `registrar.rs:250–257`) and answered by a simplification. **6** (taken first) the truncated hash replaced by a **registrar-allocated incarnation handle** (a counter from 1, never reissued) with new resource kinds `UC_SHIP_SEAT`/`DOOR`/`LIFT` and ids `(h << 24) \| index`: a bijection in its own namespace, so no collision policy is needed (§3.6, §9.1). **1** registered ships use `ShipFlight(h)` with no pilot floor (a new handle starts at epoch 0) and coalesce pending transitions by `(ship, generation)`, an old generation's executing `STALE`; legacy ships unchanged; a test with three old-key handoffs, a queued old transition and the old lease held (§3.6, §13 PR 1). **2** `Registrar::detach` now retires every handle of a strict attachment, releasing held ship seats (pose walking) and their flight control; busy (blocking lock, never `UC_BUSY`), failed (poisoned registrar: the instance fails closed) and expiry-first outcomes defined; restart tested after release and after expiry (§3.6). **4** retirement now releases everything held under the handle and removes it at once, so only live handles hold memory; delayed operations fail on a handle that no longer exists and is never reissued; caps (65,536 handles, 65,536 rows inside WP-F8 B4's, 256 per handle) and a 4.5 MiB byte bound; the hour-long same-session churn test with row and byte counts at every tick (§3.6, §13 PR 1). **3** the ABI has one lane per ship, so lanes carry three classes: exclusive identity requests (create, pad spawn, destroy: exact `uc_lane_receipt` recovery), reconciled orders (quantum, reframe, doors, lifts: matched from publications, else reconciled from state, as WP-F8 §7.3 allows) and latched demands; the scripted stream interleaves orders and demands with the full lead, identity requests outside the window; tested (§3.2, §4.2). **5** WP-F1 §6 is met as written: in a working session an exclusive request past its target always has its own lane receipt, so an unknown outcome is a broken invariant or a terminal error, and either closes the session fail-closed (nothing destroyed on a baseline, nothing left live); no amendment to F1 or F0; the pre-existing-live-id test kept (§3.4). **7** same-instant poses are only available to a white-box test: the game now blends the crossing tick like any other (tick instants exact), bounds the carry error by the links' bound without measuring it, and the test compares the rules' end-of-tick old-frame position with the published new-frame one at the same tick, with stationary, fast and rotating crossings (§5.3, §13 PR 2). **8** cross-subtree placement specified: both sides up-carried to the common ancestor with the rules' arithmetic, cancelled exactly, the difference rotated down by the transposed integer matrices; bound about 0.4 mm within 200 km; sibling tests against an oracle and the 2 cm target (§6.2, §13 PR 3). **9** `/sim/record` moved to PR 1, used by PR 2's independence test and PR 3's route (§10). **10** latency measured on live demands only (`/sim/flight/input`), from the real sample time to the end of the first frame showing the effect, `D` counted once, the scripted lead reported apart (§11.3). **11** `content_id`'s `UC_TOO_SMALL` and the zero-capacity sizing call made the explicit exception to "failure writes nothing", with guard-byte tests for every outcome; the 256-row bound registered, justified and a larger ship's placement refused by name (§9, §9.1, §14) |
| 3 | Astra (`out/review/f9-brief-astra3.md`) | 18 (8 P1, 9 P2, 1 P3); verdict revise | **Split** (r4, the coordinator's decision): Part A = PR 1, designed for implementation; Part B = PRs 2–4, a reserved design with its open items in §23. Each Part A finding was checked against the code at `0616667` (`world.rs:599–607`, `UCGrantSubsystem.cpp:231–237` and `:936–948`, `UCScenarioSubsystem.cpp:248`, `SCGarageSubsystem.cpp:709`, `registrar.rs:69`, `host.rs:293`, `:338`) and answered by a design change. **1** per-kind recovery tables (§3.4): a destroy `STALE` with the same generation live is resubmitted with the baseline's fence, a recovered destroy `APPLIED` retires and releases the reservation even when the tombstone publication was lost, a refused create goes `Failed → Gone` at once; tested across resync. **2** an exclusive request closes its lane and is targeted after every command already admitted there, so its lane receipt is always its own; tested with an older demand targeting a later tick; the three-class queue recorded as an amendment of WP-F1 §6 (§3.2, §12). **3** authority by attachment mode first: a strict session reads only its handles and gives an unregistered ship no pilot transition, so no legacy `FlightControl(ship)` epoch can reach it; every ship in a bundle session is strict; retirement refused while the incarnation is live; tests revised (one actor per attachment) and a legacy holder beside a delayed registration added (§4.2, §4.4, §9). **4** the registrar lives for the game process and is never destroyed while it runs, so handles and request ids are never reissued; a strict attach first releases the actor's legacy seats and lifts; close returns a status and a poisoned detach fails the instance closed; single-instance restart and legacy-to-strict tests (§2.1, §2.2, §4.3, §4.5). **5** retirement keeps no history (ownership and liveness checked first, absent a no-op); F9-owned structures measured in PR 1 from their real container costs; the whole registrar gated in WP-F8 B4's hour proof with F9's churn and the extra flight lease (§4.4, §4.7). **6** the host records every executed command's bytes, system commands included, in an opt-in ring read by `log_read` with gap detection; `/sim/record` replays a bound pilot claim, release and stale transition (§6, §7.3). **7** the legacy pose producer is off for strict attachments and the registrar refuses `UC_POSE` from them; a negative control forces it on and checks the registrar's pose and admissions as well as the hashes; the grant audit added (§5). **8** an explicit transitional policy: in a bundle session before PR 2, Unreal-placed ships are local for seats, doors and lifts (Garage records and pads stay shared), the N5 behaviour that changes is stated, and a class without a vehicle section stays local; tested with an RPC Golem beside the prepared fleet ship in two PIE clients (§3.7). **9** `u64` generations on the new slots; `UcShipResource` a fixed plain input array; `UcContentItem` and `UcLogEntry` under WP-F1's output-prefix rule; oversized-output and above-`u32::MAX` tests (§7). **10** (Part A) seats carry their vehicle-local pose ordinal beside the query index; the pad record's frame-local pose fixed now; zero-row registrations valid; a two-vehicle overlapping-ordinal test (§2.4, §4.1, §7.2). **18** (Part A) handles are 1 … 2⁴⁰ − 1 with the next allocation `UC_FULL`; per-call shape limits `UC_INVALID` (257 rows) and capacities `UC_FULL`; the Gladius's 256-row evidence from its own pack (§4.1, §7). **10** (rest), **11–17** and **18** (rest) are Part B's open items (§23), each with its intended direction |
| 4 | Astra (`out/review/f9-brief-astra4.md`) | 12 (6 P1, 6 P2); verdict revise (Part A at `0cdeb7d`) | Revised (r5), each finding checked against the code at `0616667` (`sim_pack.rs:303–309`, `:341`; `SCSeatRuntime.cpp:185–189`; `host.rs:133–145`, `:244`, `:342`, `:412`, `:637–660`; `lib.rs:437`, `:725`; `records.rs:173`; `registrar.rs:140`, `:150–215`; `grants.rs:258–303`; `SCShipLinkDoors.cpp:693–715`; `SCVehicleLifts.cpp:133–152`; `UCSimSubsystem.cpp:115`; `UCSimSession.cpp:510`; `UCGrantPIETests.cpp:482`; `sim-lifetime.ps1:47`) and against WP-F8 (§3.5 `Seat.pose`, §7.2 `UC_WALK`, B4, r5-20) and WP-F7 (§8 `UC_ENV_DOOR`, B-2); every finding confirmed. **Structural cut (the lead's decision) for 4, 5 and 7:** the host command log, `log_control`/`log_read`/`UcLogEntry`, `/sim/record` and `UC_CAP_LOG` moved from Part A to Part B §18.1, implemented by the first PR that consumes them (PR 2); bit 2²³ stays reserved, the two slots are allocated when that PR merges, PR 1 allocates seven slots and two records; findings 4, 5 and 7 are §23's open items r4-4, r4-5, r4-7 with their directions (armed before tick 0, contiguous publication serials and log sequences to a pinned final serial; caller admissions recorded with order and admission and target ticks, plus live-expiry and cancellation annotations, tested with a restore between ticks 11 and 60; `UcLogEntry` frozen at 200 bytes or an explicit validated stride, with `since`/`next`/reset defined); PR 1's log tests replaced by direct checks of pilot claim, release and stale transition through receipts, registrar state and publications (§6, §9). **1** a seat's `local` is its index in the vehicle's complete pose array (WP-F8's `Seat.pose`), so the `Frame` at index 0 is never taken for a seat; the content query reports no pilot flag (bits 1 and 31 reserved zero); registration takes it from the prepared seat role joined on the full pose id; tested with `[Frame, Seat, Pad, Seat]` (§2.4, §4.1, §7.2, §8.1, §9, §11). **2** a process-wide session epoch stamped on every queue request, deferred step, placement reference and background open, checked before submission; a late open closed on arrival and never adopted; the restart test delivers an old destroy and demand after the new `(X, 1)` is live, and a cancelled open (§2.2, §2.3, §3.5, §3.6, §4.6, §9). **3** an explicit entry point `create_strict_with_pack`; a bound `uc_create_with_pack` is always legacy; tested with an old-prefix client holding a legacy seat on the bound bundle beside a strict client (§4.3, §7.1, §7.5). **6** strict attachments never write presentation back: door writes carry the ordered target with access checked before the write, no correction (the registrar keeps the accepted target, failures reported locally); strict lift values only the holder's calls, no runtime publication; this covers PR 1's shared environment doors; environment lifts local in bundle sessions; the audit gains a registrar-side observation point, `registrar_admitted`; tested with perturbed door and lift presentation and a direct ABI grant submission (§1, §4.3, §5, §7.1, §9). **8** every ship operation requires the exact registered `(h, kind, index)` at decision time and creates no on-demand lease row; tested on a zero-row ship and a seat-only index (§4.1, §9). **9** an exact retry returns its original admission and terminal, a fresh request on a retired handle is denied, both views with the actor's current pose and epoch (possibly seated in the replacement); B4 preserves both in its window; tested with a lost acknowledgement and a delayed old-seat release after the replacement claim (§4.4, §8.1, §9, §11). **10** an explicit `Pending` state before admission; recovery only after `UC_ACCEPTED`; `UC_LATE` retargeted after the lane's earlier commands, `UC_FULL` retried, a create unadmitted after 600 ticks failed by name, a destroy kept trying; tested with queue saturation, a sealed target and a full lane table (§3.2, §3.4, §9, §10, §11). **11** the lane is read from the submitted header (an aperture order on its aperture's lane, a walk on its walker's), `UC_WALK` with an action is a reconciled order, without one latched; unknown kinds refused; tested with an aperture order during an exclusive ship request and a `Place` followed by movement (§3.2, §8, §9). **12** `-UCSessionMode=Legacy` gives N5's two-client gate a legacy fixture whatever the merge order of WP-F8 PR 1, the prepared scenario runs strict separately; the one-session matrix specifies `-UCNoGrants` (one unbound session), `-UCNoSim` and `-UCSimToy`, and `sim-lifetime.ps1` follows it (§2.2, §9, §10, §12) |
| 5 | Astra (`out/review/f9-brief-astra5.md`) | 11 (2 P1, 8 P2, 1 P3); verdict revise (Part A at `e11770a`) | Revised (r6) with the narrowest correct fix for each, every finding checked against the code at `0616667` (`SCVehicleLifts.cpp:267–279`, `:343`; `SCShipLinkDoors.cpp:549`, `:799–808`; `SCGrants.cpp:122–126`; `UCSimSubsystem.cpp:495`; `UCSimRpc.cpp:92`; `host.rs:244`, `:264`, `:342`, `:469`, `:605`; `registrar.rs:86–92`, `:212–215`; `uc-conformance/src/arbitration.rs:98–104`, `:347`; `content.rs:208–215`; `registry.rs:31`; `UCGrantPIETests.cpp:450`, `:1412`) and confirmed. **1** each placement attempt gets a per-session token that is never reused, carried by every teardown step and callback; a token whose placement is `Gone` or `Failed`, or which no longer holds the id's reservation, resolves to nothing; tested by destroying and re-creating `X` without a restart and delivering the first placement's reference and callback (§3.5, §3.6, §9). **2** strict toggles resolve their target from the registrar snapshot the write is fenced on, a secure order's lock is submitted from the close's granted outcome, and a strict lift is released only by the holder's input or by expiry, never on idle; tested with the rendered state perturbed before the toggle, the secure completion and the release point (§5, §9, §11). **3** a fourth, ordered class for toy and test commands: `UC_THRUST` never coalesced, with its live expiry; `UC_CLAIM`/`UC_RELEASE` applied unbound and refused bound as today; the Scheduling gate launched with `-UCSimToy`; tested with two thrusts on one lane and the RPC dispositions (§2.2, §3.2, §9). **4** a `Retiring` state: retirement is retried on `UC_BUSY` with the reservation and cleanup kept, never resubmitting `UC_DESTROY`, other codes fail closed; tested with contention on the first retirement after a lost tombstone (§3.4, §3.5, §7.1, §9). **5** the pilot-epoch checks move to a Rust test that reads the stored values; PIE uses only the claim fence, `UcActuation.pilot` and demands under the current and previous fences (`APPLIED`, `STALE`); the seven-slot contract kept (§9). **6** the simpler approach: independent first-admission counts kept by the library at admission; `registrar_admitted` becomes `admitted_counts(session, &commands, &grants)` in the same slot position; tested with a direct submit during a forced resync (§5, §7.1, §9, §10). **7** a privately stepped offline strict fixture behind a test-only cargo feature runs the production registrar paths for the incarnation corpus through `check_determinism.ps1`; the public constructor keeps live ABI tests (§4.3, §9, §10). **8** the arbiter is chosen per resource (`SCGrants::For(actor, kind)`) at every claim, write, authority check, renewal, release and cleanup; tested with a lift call and a door race on one environment actor (§5, §9, §11). **9** no record is edited: the legacy race runs on `c2_hangar`'s valid record with the switch, strict rules on `phase1_route`, the C2's row count from its own prepared pack (or `phase1_clearance` after WP-F8 PR 2), and a missing bundle stays a validation refusal where WP-F8 requires one (§2.2, §7.1, §9). **10** an environment that no frame binds is a valid row with `frame` 0 (the root, which binds nothing), documented; tested with an extra unused environment (§2.4, §7.2, §9, §10). **11** the two PIE teardown gates now assert zero registrar users, zero sessions and joined workers with the token still live, and destruction is checked at module shutdown (§9, §12). **The whole-brief review of Part A closes with this round** (note above) |
| 6 (confirmation) | Astra (`out/review/f9-brief-astra6.md`) | 6 (2 P1, 3 P2, 1 P3), all following up round-5 answers; verdict revise (Part A at `8d1164e`) | Revised (r7), the last brief-only edit of Part A; each finding checked against the code at `0616667` (`SCShipLinkDoors.cpp:593–607`, `:775–808`, `:833–849`; `SCLift.cpp:488–503`; `SCVehicleLifts.cpp:343`, `:425–444`; `SCEnvironmentAccess.cpp:229–247`; `SCLightControl.cpp:191`; `SCSeatRuntime.cpp:222–303`; `UCGrantSubsystem.cpp:609–630`; `UCGrantPIETests.cpp:308–323`; `uc-pack/src/lib.rs:39–83`; `sim_pack.rs:349–379`; `SCGrants.cpp:204–239`; `arbitration.rs:82–104`) and confirmed. **1** a secure order reads the door's open state from the registrar snapshot: closed and unlocked → the lock directly at the observed epoch (the satisfied close has no granted write to trigger it); open → the close, then the lock at its terminal epoch; tested from both starting states with the rendered state inverted and a competing reopen that defeats the lock. **2** a lift's playback retries (`RedeliverDoorLinks` after a blocked leg) and its emitted arrival interactions are presentation-only in a strict session; a shared gateway door is written only from the original press or an accepted order; tested with gateway playback perturbed before the retry. **3** the arbiter (and the queue) keep a per-attachment audit set keyed by request id, filled on the first `UC_ACCEPTED` return before acknowledgement handling; equal while a dropped acknowledgement is outstanding and after the retry; the direct-submit control kept. **4** the 256-row evidence is the real `UcShipResource` array from the production row builder for the C2, the Golem and the Gladius, with per-kind totals, not the vehicle pack. **5** the PIE pilot test waits for a publication boundary at each step (holder shown after each claim, cleared after each release) before testing `e₂`, `e₁` and the final stale demand. **6** the corpus reaches the private constructor through a feature-gated public wrapper, `ucsim::fixtures::open_strict_offline`, enabled only by `uc-conformance`. **Own pass over Part A** (the coordinator's request): every call site that submits a registrar write at `0616667` is listed in §5's inventory with its strict rule, under one rule — a strict write's value and trigger come only from an input, an accepted order or registrar state, and rendered state only presents or vetoes. Two more paths were found and closed like finding 1: `RestoreCargoDoorLocks` (close or lock chosen from `IsDoorOpen`/`IsDoorPlaying`; now from the snapshot, tested from both starting states) and the environment-access refusal (`IsDoorLocked`; now the snapshot's lock bit). Lift-emitted arrival interactions were closed with finding 2. The remaining sites (`IssueDoorGrant`, debug door orders, lift, seat and Garage claims and releases) are already input- or registrar-driven, and recorded as such |
| impl PR 1 | the implementer (Opus 5.5) | implementation notes, merged onto `main` at `84e94db` (WP-F8 PRs 1 and 2, #105, #108–#110) and `29fb107` (WP-F7 PR 1, #111) | **g1** merge order: WP-F8 added no `UcApi` slot and no registrar kind (it advertises `UC_CAP_WALK` only), so PR 1's seven slots follow `lane_receipt` at offsets 304, 312, 320, 328, 336, 344, 352 (`UcApi` 360 B), the kinds are 9, 10, 11, the bits 2²¹ and 2²², 2²³ reserved; WP-F7 PR 1 (merged at `29fb107`, data only) adds no slot and no kind; its bits (524,288, 1,048,576) stay asserted disjoint by stated value (`records.rs`), and the toy and strict bundles of the tests carry its landing sections (`uc_rules::landing::with_inert_sections`). **g2** attachments carry a registrar-minted **serial** (`Grants::attach`), and a handle names its attachment's serial: an actor re-attached by a restart never owns a previous attachment's handles though its actor id is the same (keeps §4.1, §4.4 "the caller's attachment"). **g3** `registrar_register`/`registrar_retire` on an unbound session return `UC_UNSUPPORTED` (as `grant_submit` and `grant_read` do); a legacy-bound session's registration is `UC_INVALID`, its retirement finds no handle (`UC_OK`). **g4** `admitted_counts`: commands are counted by the host at admission and kept across `uc_restore` (the count is the session's, not the checkpoint's); grants per actor from its attach, in the registrar. **g5** `UcContentItem.translation` is `UcI128 {lo u64, hi i64}[3]` (the brief's pairs, same bytes); a body's reference radius is its terrain radius `R` and its atmosphere height `top`, each floored to mm; a frame's and a body's id is the world section's frame path (`path_id`), an environment-only bundle's frame its environment's id. **g6** `/sim/ship/destroy`'s 409 is the reply's `status` field with `ok` false, and (review r5 #14) the HTTP status the harness sends: an application's error may name its status (400 to 599), any other is 400. **g7** the process registrar is created by the sim subsystem's first bound open (`UCSim::ProcessRegistrar`) and destroyed in `UCSimGame::Unregister` (module shutdown); `uc.Grants.DelayTicks` moved with it. The grant subsystem opens no session: it binds to the sim subsystem's on `OnSessionOpened` and answers its undecided requests (`bUnknown`) on `OnSessionClosing`; its `FailSession` fails the instance through the sim subsystem (one session). **g8** a close (or a replacement) that finds a background open in flight waits for it and closes the late handle on arrival before anything else, so no open ever starts beside another for the actor (§2.3); the waiting happens only when a scenario ends or restarts while its bundle loads. **g9** the lane queue assigns each lane's sequence and request ids itself (an exclusive request resubmitted after `UC_LATE` or `UC_FULL` keeps its ids): producers no longer number commands. **g10** ad hoc ids are 64 bits folded from `FGuid::NewGuid` (Windows `UuidCreate`: a random version-4 UUID). **g11** N1's toy content runs under `-UCSimToy` or `UUCSimSubsystem::SetToyForTests` (the N1b PIE tests set it). **g12** the game's identity tests run twice: on a live strict session over the repository's toy bundle with a registrar of their own (`UnrealCitizen.Sim.Identity.*`: the ledger, the queue, receipt recovery, the audit), and in PIE on the real `phase1_route` bundle (`UnrealCitizen.Sim.Identity.PIE.*`, editor module; the editor started with `-Scenario=phase1_route`), where Golems are placed by the RPC path (`PlaceShipTyped`: the content queries, the caller's pose) with an Unreal actor from the prepared level at test poses in Green Glade's exterior frame. A failed actor load after APPLIED is forced (`fail_actor` / `bFailActorForTests`): no prepared level fails to load on demand. **g13** a placed ship's actor is stamped at registration (`GrantShipId`, `GrantShipGeneration`, `GrantHandle`, its seat locals) and is shared, not local: its doors, lifts and seats use `ShipDoor`/`ShipLift`/`ShipSeat(h)` keys (`SCGrants::DoorKey`, `LiftKey`, `SCSeatRuntime::KeyOf`). A ship placed by Unreal alone (a scenario's own vehicle) is not registered in PR 1 and stays local (§3.7). Strict `SecureShip` and `RestoreCargoDoorLocks` run from the registrar snapshot for registered ships (closed and locked: done; closed and unlocked: the lock at the observed epoch; open: the close, then the lock at its terminal epoch, a door write fenced on the epoch the order observed). **g14** `SCGrants::For(Ship, Kind)` decides every door, lift and seat site; an environment's lift is local and its door shared. **g15** the actor of a proven placement is spawned once the viewer is idle and no scenario is loading (a ship or environment load resets the viewer's instances, which would take it), and an instance that was listed and vanished fails the placement (`FailProven`); its transform is the caller's (presentation only, never read back). The row builder joins seat routes to `Seat` poses on the full pose id without case (the attachment bone reaches Unreal as an `FName`). **g16** not in this PR (listed in its description), not written here: the lift controls (a held strict ship lift moved by a hook, the carriage idle before its release point, lift consequences on a shared gateway door; the Golem has no lift, and `phase1_clearance`, whose bundle carries the C2, was not prepared in this worktree and these controls were not written for it); doable with the hooks this PR has (`PlayDoorRefuseTestHook`, the direct competing write, the strict `RestoreCargoDoorLocks` path) and not written this round for time: the toggle with the rendered state inverted, `RestoreCargoDoorLocks` from both starting states, the competing reopen against the open-start secure; also not written: the two-client environment-door race and the presentation-derived grant value; the forced pose producer compares the registrar pose and admissions, not the state hashes. The 256-row evidence reads the content seats from one bundle (the route's with the C2's vehicle pack, merged by `sim-pack-merge`: a vehicle pack alone lacks the sections the rules require and does not open); the writer refuses the Gladius's vehicle pack (`seat child/4:AEGS_Gladius_SCItem_Seat_Pilot/Sit_Pos_Pilot: no Select action with a positive speed`), so its rows are built from its routes' poses without the content join. **g17** the holistic review at `34ff719` (`ucsim-bridge.md` §4): the content queries read an immutable `Arc<Content>` without the host lock and the game reads each kind once per session, failing a placement on any other code (F9-2); the registrar's attach takes the blocking lock and rolls its clock mode back when the rules refuse (F9-1, F9-7); the game's audit keeps counters (F9-3, §4.7: the lane queue's per-lane watermark relies on the library accepting a lane's requests in the increasing id order the queue assigns, and the arbiter's per-record flag and terminal count on one record per request id, every id minted fresh per actor by the process registrar's counter); the strict step reads the `ShipFlight` leases through `advance` (F9-4); a failed open logs an error (F9-6); the u64 outputs are checked for alignment (F9-8); the incarnation corpus's DLL hole is declared (F9-9, WP-N1). F9-5 is kept with its bound recorded: a close waits for the rest of one bundle open in flight (about 4.5 s for `phase1_route`), only when a scenario ends or restarts while its bundle loads. **g18** a registration that returns `UC_BUSY` (a step holds the session) leaves the placement proven and is retried on the next latches, up to the 600-tick admission bound, never taken as a refusal (tests after the fact: the before-evidence is the PIE gates' failures, `DeniedDestroy`'s "registration refused: busy"; the real bundle's long step made a busy registration likely in PIE; §3.5's "a refusal fails the placement" is for the other codes). **g19** a submit call that returns `UC_BUSY` admits nothing, so an exclusive request's first submission leaves its lane open again (its next attempt takes new ids); a resubmission keeps the lane closed for itself, as after `UC_LATE` or `UC_FULL`. Before this, a busy first destroy closed its own lane and was refused by it on every later attempt (the before-evidence: the PIE `Recreation` gate under load, "not submitted ... busy" then the lane-closed code; the toy test was added with the fix); the ledger reports a request not submitted when its cause changes (`UCSIM_PLACEMENT not submitted`) and counts the pending report and the create's 600-tick bound from the first attempt. **g20** review round 1 (Terra, `f65a071`): a fail-closed request raised inside processing (the ledger, a terminal read or submit) is recorded and applied when that processing returns, the latch stopping at once; the teardown's step 2 is the ledger's (each member of the ship's frame reframed into the frame the ship is in, `UC_REFRAME`, and the destroy waits for a publication without members) and step 3 releases the ship's held seats and lifts; the actor is checked before every registration attempt; a close removes its placements' actors. Strict toggle presses resolve their action from the registrar's snapshot (`IsDoorOpenForOrders`), never the rendered pose. The lift controls are written (`UnrealCitizen.Sim.Identity.PIE.LiftControls`, a registered C2 under `-Scenario=c2_hangar`) and not run: `c2_hangar`'s prepared bundle predates WP-F7's landing sections and is refused (`incompatible`), and its re-prep (or `phase1_clearance`'s) waits for the 20 GB of free memory prep needs. **g21** review round 2 (Terra, `b264a23`): the teardown lets the ship's grants go through the runtimes that hold them (the first person's seat runtime releases its seat and stands the character up once the release is decided, or abandons a claim in flight; the vehicle releases its lifts) and waits until nothing under the handle is held or undecided, releasing through the arbiter (its holder told) a grant no runtime holds; each member's evacuation is reconciled at every latch against the session's current view (one reframe per member in flight, retried when it was not admitted or the member is still aboard at or past its target tick), the destroy going once the view shows the frame empty; a door order's fence is optional and apart from its value (zero is the epoch of a door never written); a toggle is decided and fenced on one registrar snapshot (`ToggleShipDoor`, replacing `IsDoorOpenForOrders`, and the lift network's toggle the same) and refused when that snapshot is unavailable; an order already satisfied by its snapshot, or by the write that beat it, runs its follow-up at that snapshot's epoch (a secure close queued behind another close still locks); an ad hoc redraw carries the actor job to its replacement, exposed as `ReplacementOf` and `replaced_by`. `c2_hangar` re-prepared on the head (warm cache): the lift controls run, the lift's gateway doors opened first (the leg was blocked, so the first version checked a lift at rest). The Scheduling gate waits for the game to settle before its phases (without a scenario it measured the start's environment load). The link-delivered toggle has the fix and no control of its own (no interaction in the test ships delivers a toggle verb to a door the lift does not drive). Three of §9's PR 1 negative controls are not written: the lift consequences on a shared gateway door, per-resource dispatch's two-client door race, and the presentation-derived grant value. **g22** the three are written (the coordinator's decision: the brief is the contract). No prepared environment has a lift (phase1_route's rest stop: 137 doors, c2_hangar's hangar: 17, neither a lift nor a door link), so §5's fallback registers a fixture actor as the environment: the scenario's C2 in each of two PIE clients on c2_hangar (`SCGrants::EnvironmentForTests`), its lift local and its doors shared (`UC_DOOR`, one key in both clients); `PIE.Dispatch` and `PIE.LiftGateway` run there. The lift-consequence control found the lift authority check (`LiftAuthorityNow`) still on the per-actor arbiter, which the per-resource rule names: an environment lift's consequences were dropped as "Lift control ended" (and that masked a broken redelivery guard); it now asks the lift's own arbiter. The presentation-derived value has a typed write path (`UUCGrantSubsystem::WriteTyped` with `UCCanon::FCanonGrantValue`, read back from the registrar; a presented value only through a test-only constructor), and the audit names the producer of any such write; the production door, seat and lift writes still pass `int64` values through `ISCArbiter` (the plugin has no typed values), so the attribution covers the typed entry. No interaction in the prepared content delivers a `Toggle` to a door (the only door-verb links are the C2's elevator buttons, `Open`, and its lift's arrivals, `Close`), so the lift network's toggle branch has no control without new content. §3.5 sets no time bound on the teardown's wait for the ship's grants (its only timer rule is "never on a timer" for a destroy denied for members): none is added **g23** review round 3 (Astra, `ab3b5f5`): a terminal code met inside an identity-ledger operation (a teardown's release) defers the close until the operation returns (the ledger counts its depth; the arbiter stops using the session at once); `OnGone` gets a snapshot; a cleanup handle is bound to the session epoch it was issued in; an accepted cargo transition arms the relock; a strict lift's input writes its call (the requested stop) under the held fence and renews the lease, nothing else renews it (its lease runs out `TTL_TICKS` after the last call); a destroy denied for a member boarding late re-enters the evacuation; held ship doors are released at teardown with seats and lifts; the session failing closed fails its scenario, a scenario failing cancels its bundle open, and only a poisoned registrar refuses a restart; strict writes carry their provenance through the production path (`FSCGrantValue` with `WriteValueAt` / `UseValue`; the typed test-only path is gone); the fence controls' competing writes come from a second client on a shared environment door (`PIE.SharedDoorFences`); the scheduling driver runs on the toy session only and the gate requires its thrust applied; a ship the writer refuses is an outstanding gate (`PIE.ShipRowsGladius`), never witnessed from its own routes; the environment fixture is automation-only and names its two actors weakly; `UcShipResource` is 8-byte aligned on both sides; `PilotEpoch` is gone (the flight fence is the registrar's `flight_epoch`) **g24** review round 4 (Astra, `6e185d2`), with a lifecycle table of every owner, state and event in the PR description: a scenario run that fails ends its bundle session (`EndBundle`: closed, its placements' handles retired by the detach, an open in flight closed on arrival) and the instance returns to the legacy session; a refused replacement open, on arrival or at once after the old session closed, fails the owning scenario (`OnOpenRefused`); a removal of a placement's actor (`/ship/despawn`, `sc.Vehicle.Destroy`) asks the ledger for its teardown (the viewer's instance owner), and a live placement whose actor the viewer no longer lists (a reset) is torn down; an actor whose placement is not registered yet, or is being torn down, takes no new claim, write or use (`ESCGrantGate`, `SCGrants::ForNew`; releases unchanged), and the teardown asks a seat still taken to leave at every latch; a strict ship (registered, or pending) publishes no legacy seat catalog; a pending failure is bound to its session epoch and discarded at that session's close, the arbiter's deferred and read failures with it, and a rebind clears the arbiter's failed state; every close of the arbiter tells each held grant's holder of its loss once; the strict cargo relock is bound to the epoch of the transition it follows (then of its own close, whose lock follows only that close's own accepted write: a close satisfied by another actor's write is that write) and is consumed by any other write (the competing reopen wins), and a strict door's playback neither arms a relock nor forwards cargo access to linked doors; a lift input's call comes from one mapping (`FSCInteractionNetwork::CallOf`: a carriage's stop slot, a node's ascent or descent request; door orders and a cancel call nothing), shared by the press path, the console (`LiftRequestInput`, `LiftDoorsInput`, `sc.Lift.Call`) and the controls, and an input that calls no stop writes and renews nothing; the RPC pose and the route's other integers are parsed strictly (an integer below 2^53, or a decimal string; type, range and integrality checked) and the integer `PlaceShip` (no caller) is gone; `stored_pilot_epoch` takes `&UcSession`; an ad hoc redraw follows only a create DENIED with its id live in the receipt's publication (`bIdLive`); the focused seat, `SEAT_CLAIM`/`SEAT_DENIED` and `/grants/keys` name the production keys and kinds, and `/grants/view` takes `ship_seat`, `ship_door`, `ship_lift`; the unused `TeardownAll` is gone **g25** review round 5 (Astra, `18f34ee`): work never continues after a close or a failure inside the same call stack — every grant decision is delivered against the session it was read under (answered unknown, never installed, once that session has closed), the arbiter's loops stop when the bound session changes, and a pending failure stops every further submission (the lane queue, the arbiter) and all actor work until the stack has unwound; a broken invariant halts the ledger at once; a press on a ship that registers or tears down is refused whole; the arbiter refuses new claims, uses and sets of a ship whose placement is not live, and the teardown releases this actor's registrar holds the cache does not know; every created session's close is recorded alike and a poisoned one fails the instance closed; the registrar's stop and detach answer from the lock they acquire and `uc_destroy` reports its detach; a Ready instance without its actor is an actor lost; a run on the legacy session fails with it; the RPC reader keeps number tokens and the pose takes integer literals only; `/grants/view` reports a failed read; an application's error status reaches the wire (409 for stale references); strict request kinds are named in records and logs **g26** review round 6 (Astra, `e38c70e`): one delivery point per game instance — no callback of outside code (a grant completion, a loss notice, `OnSessionFailed`, `OnOpenRefused`, `OnPublication`) runs inside a lifecycle operation (the sim's latch or close, the arbiter's latch, sample or close, the ledger's operations); each is queued with the session it is owed by and delivered by `UUCSimSubsystem::DeliverPending`, which the tick hook calls after both latches (and `Deinitialize`, for what a close queued last), in the order queued, then applies the lifecycle requests deferred meanwhile. A request made inside an operation (`Restart`, `FailSession`, `EndBundle`, `OpenBundle`, the arbiter's terminal failure) waits for that point; a pending failure is applied after the answers already queued (a decision read before a terminal is delivered as decided, the work its callback starts refused), and a restart a callback asks for at the delivery point takes effect at once. An answer owed by a session that has closed since is delivered as unknown (session closed), never as a success, exactly once; a granted claim's hold is installed at the decision and its loss callback when the grant is delivered, so a claim whose session closes in between gets one unknown answer and no loss notice; `Abandon` reaches queued answers (a decided claim abandoned before its delivery runs no callback and is released), and an answer given at once returns a handle `Abandon` accepts. A close takes the exact session handle first; the ledger finds a placement again by its token after calling its owner. A terminal read anywhere stops the session's work at once (the lane queue, the arbiter, actor work); the teardown waits while a row of the ship does not read, and releases a raw hold under the fence it read; the ship gate is checked again before a request's first admission; `/grants/submit` and `/sim/wait` replies are settled by their session's close; a legacy restart whose replacement does not open fails the instance and its run; a cargo relock outlives no arbiter session (`ISCArbiter::SessionGeneration`); a vehicle ordinal is decimal digits within `uint32` **g27** review round 7 (Astra, `ca220ae`), completing the delivery queue: one coordinated shutdown per instance (the first subsystem to deinitialize marks the instance shutting down before any teardown callback, refuses open, restart and bundle open from there, closes the session and drains both queues in their one order to empty, asserting it empties, before either owner goes); the arbiter's watch presents another actor's door and lift state at the delivery point (`OnDoorMotion`, the lift's request and phase delegates never inside the latch); a placement's viewer instance is removed at the delivery point and the actors of proven placements run after both latches (`PostLatch`), so `OnVehiclesChanged` never runs inside an operation; publication subscribers are checked one by one against their session; deferred lifecycle requests keep their request order and session, and they and the pending failure take their place in the one delivery order (a failure waits only for what was queued before it); a deferred release's answers keep the caller's handle, and a cleanup handle searches only its own session's queued answers; the ledger stops at a failure pending (before each placement and every direct registrar call); door orders and cargo relocks (strict and legacy) are stamped with their arbiter session (`ISCArbiter::SessionGeneration`) and settled, never written, in a later one; an old `/sim/wait` leaves the replacement's pins alone; a decided `/grants/submit` replies from its settlement; an unknown answer is counted once; the destroy observer gets a snapshot **g28** review round 8 (Astra, `654cd5f`), the classes closed by five invariants (I1 no re-entry, I2 one owner settled at its end, I3 stable storage, I4 exactly-once, truthful, fail-stop, I5 one admission gate), superseding g26 and g27 where they differ: a lifecycle request made inside an operation or during shutdown is refused, not deferred (`Restart` and `OpenBundle` answer false, `EndBundle` changes nothing, each logged `UCSIM_LIFECYCLE ... refused`); only a failure requested inside one waits, as the pending failure, at its place in the delivery order; every tick phase holds the lifecycle scope, `PostLatch` (the actors of proven placements, the debug actor's recreation) and `Sample` included, so a viewer notification during a placement's spawn runs inside an operation and its restart is refused; an entry held across a call into outside code is found again by token and epoch (the sim's actor jobs, the ledger's placements) and a publication subscriber is invoked itself, not a copy; where a replacement session is adopted, every surviving vehicle settles what it carries for the session that ended (stamped door orders with their waiters' answers, a pending secure lock, a cargo relock, lift claims, which carry an identity their completion and loss must match) and a shared door's order made with no live session is refused at enqueue; the ledger gates all its work on `Stopped()`; a deferred release's handle travels on its record; `Releasing` settles with its request; the scan publishes a terminal stop before resolving its decisions; `/grants/submit`'s settled reply carries the fields captured at delivery; the shutdown drain ends only on empty queues; every decimal integer of the `/sim` and `/grants` routes is read by one reader (an integer literal or a decimal string, exact over 64 bits); every admission of new ship work asks `UUCSimSubsystem::ShipAdmits` (the arbiter's enqueue and first admission, and through `SCGrants::SetAdmissionQuery` the actor's seats, door orders, lift claims and presses) **g29** review round 9 (Astra, `d92123d`), two structural changes superseding g28 where they differ. (S1) I1 is an allow-list: the lifecycle entries (`Restart`, `OpenBundle`, `EndBundle`, `FailSession`, `PlaceShipTyped`, `DestroyShip`, `Shutdown`, `ShutdownDrain`) run only while an allowed caller holds `UUCSimSubsystem::FLifecycleEntry` around the call itself (the RPC routes `/sim/restart`, `/sim/ship/create` and `/sim/ship/destroy`; the scenario's bundle open and its run's end; both subsystems' `Deinitialize`; the arbiter delivering its own terminal; the tests' top level) and with no lifecycle operation on the stack, and each holds an operation for its whole body; anything else is refused (logged `UCSIM_LIFECYCLE ... refused`, counted, an `ensure` outside automation) and answered, and a failure asked for by anyone else is the pending failure. Every adoption is an operation. The viewer's owner hook (`TeardownForViewer`) is queued to the delivery point inside an operation, never refused. Outside code may still run inside an operation; it cannot enter a lifecycle there or at the delivery point. (S2) everything a vehicle holds for a grant session is one transient struct (`ASCVehicle::FArbiterSession`: door orders and their waiters, pending secure locks with an identity, cargo relocks, a sensor's open, lift claims with their queued inputs, lift follows), stamped with the session's generation, never saved, reached only through `Grants()` (null on a generation or serial mismatch) and asked again after every call into outside code; swapped, every waiter settled once, at adoption, at the first new work after a generation change and when the actor goes (`EndPlay`, `Destroyed`), a local order it exposes issued at the delivery point; answers owed outside the adoption go to the instance's delivery point (`SCGrants::PostAnswer`). Also: a decision's receipt travels with its completion (`/grants/submit` never reads history); an admitted use is never dropped by a lost hold; a terminal transport code at the ledger's membership read or registration publishes the stop; a terminal first create submit fails the placement; the combined failure predicate guards `ReadView`, `RegisterSeats` and the debug actor's recreation; a `/sim/wait` pin lives as long as its deferred wait; the admission gate's refusal is local (no registrar terminal, `refused_locally`); environment access reads the lock as orders do; a grant route's resource id is the whole hex string **g30** review round 10 (Astra, `78ccaab`), completing g29's chokepoints: (I1) a lifecycle entry takes a passkey (`UUCSimSubsystem::FLifecycleKey`) only the named owners can make (the subsystem, the scenario, the grant subsystem, the RPC dispatch, the editor tests), and is neither copied nor moved; code outside reads the ledger, the session and the lane queue through const views, and the grant subsystem's mutable session, the session delegates and the viewer's teardown hook are private; every delivered callback runs with no entry lent, the shutdown drain's included. (I2) the arbiter's unbind settles every surviving vehicle's session state (a terminal close with no replacement strands no waiter); the door enqueue and the cargo relock find their struct again by serial after their last call-out (a relock has an identity); the strict registration (handle, generation, seat map) is stamped with the arbiter session that registered it and read only through checked accessors, cleared and the gate set to `Leaving` at unbind, before the actor's deferred removal. (I4) a teardown that observed a terminal error is a halt (`DestroyShip` false, the cause told; `/sim/ship/destroy` answers it with status 503 and `halted: true`, never the stale reference's 409); a submission rejected before admission carries its admission code and no registrar terminal; the local refusal survives `/grants/submit`, `GateArbiter` and `LiftInput`; a fence comes only from a read that succeeded; presentation and `/sim/debug` wait on no pending failure; the audit's codes are classified. Cargo access reads the registrar snapshot at both entries and fences the door order on its epoch, a refused door refusing the grid; a sensor arms only on its own accepted open; a held lift's input asks the registrar for its authority first (`LiftAuthority`: holds, lost, unknown); a lift stop is validated before any claim or call |
