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
  changes (incarnation handles, authority by attachment mode, retirement, detach, the process-lifetime registrar), the
  one submission path with typed provenance, the host-recorded command log (`/sim/record`), the content queries and the
  ABI additions PR 1 needs. Sections §1–§12. Part A gets its own implement verdict and is implemented first.
- **Part B, a reserved design: PRs 2–4.** Placement on pads, input, presentation, origin following, the HUD,
  presentation independence, measurement and the flight-feel session. Sections §13–§23. It stays as written, with the
  known open findings listed against it (§23) rather than resolved now, and it is re-reviewed when Part A has merged and
  after WP-F7 Part A and WP-F8 PR 2.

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

**Part A — designed for implementation.**
1. **PR 1 — Session content, ship identity and the registrar.** One live session per game instance, bound to the
   process-lifetime registrar and created from the scenario's recorded bundle (§2); the identity ledger: requested ids
   reserved across producers, the three-class lane queue, per-kind receipt recovery, failing closed, teardown (§3);
   incarnation handles, authority by attachment mode, retirement, detach and the legacy-to-strict switch (§4); the one
   submission path, typed provenance, the audit, the legacy pose producer disabled for strict attachments, negative
   controls on the real grant path (§5); the host-recorded command log and `/sim/record` (§6); the content queries (§7.2);
   RPC routes for ad hoc ships at canonical poses (§3.6). **The transitional policy** for ships Unreal still places
   (§3.7) holds until PR 2. **Exit:** §9. *Needs:* F1, F4, F5, F6, F10 (merged). World-less scenarios have no bundle
   until WP-F8 PR 1 and keep the legacy session.

**Part B — reserved design (§13–§23), re-reviewed before PR 2.**
2. **PR 2 — Placement, input and publication-driven presentation** (§13–§15, §18). *Needs:* PR 1, WP-F7 PR 2
   (`UC_PAD_SPAWN`, `UC_PAD_LEASE`, `UcPad`, `UcLanding`, content resource ids, `IN_PAD_VOLUME`), WP-F8 PR 2 (the
   migrated `phase1_route`).
3. **PR 3 — Origin following, environments at world frames, the HUD, the in-game route routes** (§16, §17). *Needs:* PR
   2; the bot comparison of the route needs WP-F7 Part B's witness and replay facility.
4. **PR 4 — Measurement, packaging check, the flight-feel session** (§19, §20). *Needs:* PR 3; for the whole trip,
   WP-F7 PR 2 and the owner's answer to WP-F6 §16.

**Numbering** (WP-F7's rule, Deliverables, applied to F9). F9 adds no pack section, command, event, registry encoding,
checkpoint or `RULES_VERSION`.
- **Capability bits are fixed now, whatever the merge order:** `UC_CAP_INCARNATION` = 2,097,152 (2²¹),
  `UC_CAP_CONTENT` = 4,194,304 (2²²) and `UC_CAP_LOG` = 8,388,608 (2²³). 65,536 is `UC_CAP_FP_MODE` (#105), 131,072 and
  262,144 are WP-F8's, 524,288 is WP-F7's and 1,048,576 WP-F7's conditional second bit. PR 1 asserts at compile time
  that every bit of the merged mask, WP-F7's and WP-F8's are pairwise disjoint from F9's.
- **Registrar resource kinds** (the `kind` of `grant_submit` and `grant_read`, today `UC_SEAT` 1 … `UC_LIFT` 8) are
  allocated like commands, at the first PR that introduces them: F9 PR 1 plans **`UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10,
  `UC_SHIP_LIFT` 11**; if another package's kinds merge first, F9's take the next three, in this order. Flight control
  under a handle is internal to the registrar and has no caller-visible kind.
- **Function slots are allocated when the first PR that introduces them merges**, appended to `UcApi` in each package's
  stated order, and never move afterwards. F9's seven slots (§7) come in this order: `registrar_register`,
  `registrar_retire`, `content_count`, `content_item`, `content_id`, `log_control`, `log_read`.

  | Merge order | F9's slots |
  | --- | --- |
  | F9 PR 1 before any other package adds a slot | immediately after `lane_receipt` (the last slot at `0616667`) |
  | another package's slots merge first (WP-F8 Part B plans a sample-read call, PR 3) | immediately after that package's last slot, in F9's order |

  F9's PR description and the contracts it amends state the final offsets.
- **Records.** F9's new records (`UcShipResource`, `UcContentItem`, `UcLogEntry`) start at their own v3.0 sizes. F9
  grows no existing record.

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
- `/sim/restart` is a replacement on the current scenario's content.

### 2.3 Loading the bundle

- **Which file.** The record's `bundle.pack`, never a derived name (WP-F10 §3). The config copies the negotiated
  table's `toy_config` (rules identity and seed), sets `mode = UC_LIVE`, `pack_digest` to the record's `bundle.digest`,
  `registrar` and `actor`. `uc_create_with_pack` refuses a digest mismatch and a bundle without a required section
  (`UC_INCOMPATIBLE`); the game refuses the scenario with the code and never falls back to the toy content.
- **Off the game thread.** The read and `uc_create_with_pack` run on a background task through `UCSim::Call`; the handle
  is handed to the game thread when the task ends and used only there. The scenario stays in `Loading` meanwhile.
- **The seed** is `toy_config.seed` (Declared, §11); the session's open line logs the bundle digest, rules identity,
  seed and attachment.
- **Memory.** Private bytes with one and two PIE clients on `phase1_route` are reported.
- **Library features.** A bundle session needs `UC_CAP_INCARNATION`, `UC_CAP_CONTENT` and `UC_CAP_LOG` advertised
  **and** a table `size` covering their slots (§7.5); otherwise the game refuses bundle scenarios ("library too old")
  and keeps legacy sessions.
- **Packaged builds** are Part B's (§23, item 17); PR 1 runs in the editor and in `-game`.

### 2.4 Content the game needs (§7.2's queries)

The game decodes no pack. At scenario start it asks the session once and keeps the answers:
- each **vehicle**: ordinal and section id; a placement's class resolves to its ordinal by that id, case-insensitively
  as WP-F10 compares classes, and must equal the record's `vehicles` index;
- each **environment section**: ordinal, id and the content frame that binds it;
- each **content frame**: parent, exact translation in s-units, static orientation, whether it spins;
- each **destination**: ordinal, frame, id and `on_parent_surface`;
- each **body**: frame, reference radius and atmosphere height;
- each **seat**: its vehicle ordinal and its **vehicle-local `Seat` pose ordinal** (the ordinal WP-F8's `UC_SEATING`
  stores) beside the query's own index, its full pose id, and, once WP-F8 PR 1's `interior` section is present, its
  pilot flag. The query index enumerates seats vehicle by vehicle in vehicle ordinal order, then by local ordinal; the
  local ordinal restarts at 0 for each vehicle;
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
`Requested → Live → Leaving → Destroying → Gone`, or `Requested → Failed → Gone`, with the lane, request ids, target
ticks and the incarnation once proven.

`FUCLaneQueue` is the game's **only** submission path into the session (§5). A lane is the command header's entity
(WP-F1 §2), so a ship's create, destroy, demands and orders share its lane; the ABI has no second lane for a ship. The
queue therefore has three classes of request:
- **exclusive** — the identity requests `UC_CREATE`, `UC_PAD_SPAWN` (Part B) and `UC_DESTROY`. To admit one on lane `L`
  the queue (1) **closes `L`** to every producer, (2) targets the exclusive request **after the latest target tick of
  every command already admitted on `L`** (the queue tracks it per lane), and (3) keeps `L` closed until the request's
  terminal receipt is matched. Every earlier command of `L` therefore executes before it, nothing after it until it is
  resolved, and `uc_lane_receipt(L)` returns its receipt whenever it is read after its target;
- **reconciled** — orders on a live ship: `UC_QUANTUM`, `UC_REFRAME`, WP-F7's `UC_ENV_DOOR` and, from WP-F8 Part B,
  `UC_DOOR_ORDER` and `UC_LIFT_CALL`. They interleave with demands and with one another; their receipts are matched from
  publications, and one lost across a resync is reported "outcome unknown" and reconciled from the published state,
  never resubmitted blindly (WP-F8 §7.3's "otherwise reconciliation with current state");
- **latched** — `UC_DEMAND`, and from WP-F8 `UC_WALK`: each supersedes the previous one (WP-F4 §3); receipts counted,
  never recovered.

**Amendment to WP-F1 §6** (recorded there by PR 1): "each lane has at most one outstanding request across all of the
game's producers" becomes "an **exclusive** identity request is the last admitted command on its lane, targeted after
every earlier one, and alone on the lane until its terminal is matched; orders on a live ship are reconciled from state;
demands are latched". The guarantee F1 needs — the create's and destroy's outcomes are always recoverable exactly — is
kept.

### 3.3 Usable only after a matched `APPLIED`

**Ownership is proven only by a terminal receipt matched by `(lane, request_id)`** — from the publication, or, when lost,
from `uc_lane_receipt` — and a baseline that agrees. **The baseline alone is never proof** (WP-F1 §3). Until stamped,
the actor is a pending placement with no registrar resource.

### 3.4 Recovery, per kind

A request's receipt is read from the publication of its tick; if the latch resyncs past it, from `uc_lane_receipt` (§3.2
guarantees it is that request's). `UC_BUSY` asks again next frame.

**Create** (and, in Part B, `UC_PAD_SPAWN`):

| Receipt | Baseline | Then |
| --- | --- | --- |
| `APPLIED (id, g)` | the incarnation live | stamp; register (§4.1); `Live` |
| `APPLIED (id, g)` | absent or another generation | broken invariant (only the game destroys its ships): fail closed |
| `DENIED` (requested id live, bad ordinal, limits) | — | `Failed`: nothing was created; the reservation is released at once (`Gone`) |

**Destroy** of `(id, g)`:

| Receipt | Baseline | Then |
| --- | --- | --- |
| `APPLIED` | `id` absent | retire the handle (§4.4), release the reservation: `Gone` — also when the tombstone publication itself was lost |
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
  5. once the destroy is proven, the handle is retired (§4.4).
- **Scenario end and session close** run teardown for every live placement; what is pending when the session closes
  ends with it, and detach (§4.5) releases what was still held.

### 3.6 Ad hoc ships

`/sim/ship/create` takes a vehicle class, a content frame, a position in millimetres and an orientation: the RPC caller
is an input source, like a player, and the pose is canonical (never an Unreal transform). It is `UC_CREATE` under §3.1's
id, on the identity path above. `/sim/ship/destroy` runs teardown. PR 1's identity tests use these routes.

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
- **Rows.** Each row is a ship seat (its vehicle-local `Seat` pose ordinal and pilot flag), a ship door or a ship lift,
  with an `index` (a seat's local pose ordinal; a door's or lift's ordinal in the actor's doors or lifts, stable for the
  actor's, and so the incarnation's, lifetime). **Zero rows is valid** (a ship with no seat, door or lift): the handle
  is allocated and nothing else.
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

A bundle session attaches its actor **strict**. A strict actor:
- may not use `UC_SEAT`, `UC_LIFT` or `UC_POSE` (refused at admission, `UC_INVALID`); its ship resources are the
  `UC_SHIP_*` kinds, granted only when the handle exists **and belongs to its own attachment** (checked in
  `Grants::apply`, so a retirement between admission and decision still denies);
- keeps the shared kinds: `UC_PAD` (WP-F7's content resource ids, Part B), `UC_GARAGE` (`FleetId`) and `UC_DOOR`
  (environment doors, request-path keys, WP-N5), as today.

**The legacy-to-strict switch.** The game instance's actor first attaches through a legacy session (§2.2); it may hold
legacy seats there. **A strict attach first releases every `UC_SEAT` and `UC_LIFT` lease the actor holds**, through the
existing release path (a seat clears the pose to walking and releases its legacy `FlightControl`), under the registrar's
lock, before the attachment becomes strict. Other legacy leases (pads, Garage records, environment doors) stay as they
are. So the actor's first strict claim is never blocked by a legacy seat (`grants.rs:232`).

### 4.4 Retirement

`registrar_retire(session, ship, generation)` (§3.5 step 5; WP-F8 B4: "F9 reclaims destroyed incarnations'"):
1. **ownership and liveness first, before any mutation:** the handle is looked up by `(the caller's attachment, ship,
   generation)`; **absent is a no-op** (`UC_OK`, nothing done: a second retirement, or never registered); present while
   that incarnation is still live in the caller's session is `UC_INVALID` (retirement cannot strand an active canonical
   pilot);
2. under the registrar's lock, in one step: every lease held under `h` is released through the existing release path —
   a held seat clears its holder's pose (walking, pose epoch + 1) and releases `ShipFlight(h)`, using the seat metadata
   still present — and then the handle, its index entry, its rows and every lease row under it are removed.

Nothing of `h` remains and no history is kept. A later request naming `h` finds no handle and is **denied**; handles are
never reissued, so it can never reach a newer incarnation. A holder whose release arrives afterwards gets "not granted"
with its authoritative pose walking, which N5b already treats as a walking baseline.

### 4.5 Detach

Closing or replacing a session detaches its actor (`Registrar::detach`). For a strict attachment, detach also **retires
every handle of that attachment** (§4.4 step 2 for each), so a replacement session's actor holds no ship seat and can
claim at once. Shared leases keep N5a's rule (fenced until release or expiry).
- **Busy:** detach takes the registrar's blocking lock, as `stop` does, so it is never `UC_BUSY`.
- **Failed:** a poisoned registrar makes the cleanup untrusted: `uc_stop` returns `UC_POISONED` (a new return of an
  existing code), `Close` reports it (§2.2), and the instance fails closed. The registrar is replaced only by restarting
  the process.
- **Expiry first:** a seat whose lease expired before the close was already released by expiry; detach finds nothing.

### 4.6 What this guarantees, and what stays shared

- A re-created ship (`generation + 1`, or generation 1 in a replacement session or another PIE client) has a new handle
  and so new seats, flight control, doors and lifts: no lease, door value, lift state or pilot epoch is inherited.
- A delayed operation of the old incarnation is denied by the registrar (no such handle) or is `STALE` in the session.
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
  then PR 1 reports the total, ungated.

## 5. One submission path, and nothing flows back

**The rule** (`docs/04-persistent-universe.md` §2, §3): no gameplay mutation outside a core command, and never Unreal
mutating sim state.
- **One path.** `FUCSimSession::Submit` and `SubmitInOrder` become private to the session wrapper, callable only by
  `FUCLaneQueue`. Every producer — the identity ledger, `/sim/submit`, the toy content under `-UCSimToy`, and Part B's
  input — goes through it. The corpus runner keeps its own offline session. Every submitted request is recorded
  `(lane, request_id, kind, producer)`.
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
- **Audit.** Every command event of the session's publications with a non-zero `request_id` must match a queue record,
  and every grant admission the registrar reports for the actor must match an arbiter record; an unmatched one is a
  bypass, counted and failed in every automation run.
- **Negative controls** (PR 1), each of which must be detected:
  - a test-only raw session submit outside the queue: the audit reports it;
  - **the real grant path:** the legacy pose producer forced on in a bundle session (a test switch) — the registrar
    refuses every `UC_POSE`, the actor's registrar pose (`x_mm`, epoch) is unchanged, no admission is recorded, and the
    session's state hashes equal a run without the switch;
  - a test-only grant write whose value is derived from a presented transform (through a test-only constructor of the
    value type): the audit names the producer, and the registrar state differs from the control run, which the test
    detects by comparing the registrar's view of the resource with the control's.
  Part B adds the presentation-independence runs (§18).

## 6. The command log at the host (`/sim/record`; `UC_CAP_LOG`)

Publications carry a system command only as an event without its payload, so replay needs the commands themselves:
- **The host records every executed command** — caller commands and system commands (`UC_PILOT`; `UC_PAD_LEASE` when
  WP-F7 lands) — as its 176 bytes, in execution order, with the tick and a log sequence number, in a ring the caller
  enables per session (`log_control(session, capacity)`; disabled by default). Receipts and state hashes come from the
  publications, which the game records beside the log.
- **`log_read(session, since, out, capacity, count, next)`** copies entries in order from sequence `since`. If the ring
  has overwritten entries the caller has not read, the call returns `UC_RESYNC` with `next` at the oldest retained entry:
  a **recording gap**, which marks the recording invalid (`/sim/record` reports it).
- **`/sim/record`** writes a recording: bundle digest, rules identity, seed, the session's initial tick and state hash,
  every log entry, every publication's receipts, events and state hash, and any gap.
- **Replay.** A recording is replayed in an unbound offline session on the same bundle through a test-only `ucsim`
  injection that places each command at its recorded execution position (the facility WP-F7 §23 B-2 describes; whichever
  package lands first owns it, and the other uses it). Equal receipts, events and every tick's state hash, or the first
  difference named.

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
  or `UC_OK` with `*required` = 0 for an empty id. `log_read`'s `UC_RESYNC` writes `next` and a zero `count`.
- **Shape versus capacity:** a request that breaks a per-call shape rule (a count above a per-call limit, an index of
  2²⁴, a repeated row) is `UC_INVALID`; one that is well formed but would pass a registrar capacity (handles, rows) is
  `UC_FULL`.
- `UC_BUSY` as everywhere for nonblocking calls.

### 7.1 Incarnation handles (`UC_CAP_INCARNATION` = 2,097,152)

| Slot | Contract |
| --- | --- |
| `registrar_register(session, ship u64, generation u64, rows *const UcShipResource, count u32, handle *u64) → u32` | the session bound and strict, `(ship, generation)` a live ship of that session; atomic: on `UC_OK` a new handle (§4.1) is written to `*handle`, else nothing changes; `count` 0 to 256 (above: `UC_INVALID`); `(kind, index)` pairs distinct; `index < 2²⁴`; a second registration of one incarnation `UC_INVALID`; caps `UC_FULL` |
| `registrar_retire(session, ship u64, generation u64) → u32` | §4.4: absent → `UC_OK`, nothing done; the incarnation still live → `UC_INVALID`; else releases and removes everything under the handle |

`UcShipResource` (24 bytes, a plain input array, fixed for the major): `size u32` (0), `version u32` (4), `kind u32` (8:
`UC_SHIP_SEAT`, `UC_SHIP_DOOR`, `UC_SHIP_LIFT`), `index u32` (12), `pilot u32` (16: 0 or 1, seats only), reserved
`u32` (20). The game forms each id as `(handle << 24) | index`. `registrar_create`, `registrar_seats`, `UcSeatSpec`
and the legacy kinds are unchanged.

**The 256-row bound** (register row, §10): one registration describes one ship; 256 covers the route's ships with room
(PR 1's archive test reports the C2's and the Golem's seats, doors and lifts from the `phase1_route` bundle, and the
Gladius's from a Gladius vehicle pack the archive test writes itself), and it bounds the call's work under the
registrar's lock. **A ship needing more** is refused (`UC_INVALID`, the count named): its placement fails; raising the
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
environment's binding frame; a destination's, body's or pad's frame; a frame's own id), `owner u32` (20: a seat's
vehicle ordinal, a pad's environment ordinal, a frame's parent), `flags u32` (24: bit 0 a destination's
`on_parent_surface`, bit 1 a seat's pilot flag, bit 2 a frame spins, bit 31 "seat flag known"), `local u32` (28: a
seat's vehicle-local `Seat` pose ordinal), `resource u64` (32: a pad's content resource id), `value_mm [2] i64` (40: a
body's reference radius and atmosphere height, floor mm), `translation [3]` as `lo u64, hi i64` pairs (56: an `i128`
in s-units — a frame's exact translation in its parent; a pad's position in its frame), `orientation [4] i32` (104: a
frame's static orientation at 2³⁰, a spinning frame's at tick 0; a pad's orientation in its frame). Every field is
copied or exactly derived from `uc_rules::Content`; the radius rounding is WP-F5 F5-2's.

### 7.3 The command log (`UC_CAP_LOG` = 8,388,608)

| Slot | Contract |
| --- | --- |
| `log_control(session, capacity u32) → u32` | enables the log with a ring of `capacity` entries (1 to 1,048,576; 0 disables and frees it); changing it clears the ring |
| `log_read(session, since u64, out *UcLogEntry, capacity u32, count *u32, next *u64) → u32` | §6; `UC_NO_DATA` when nothing newer; `UC_RESYNC` on a gap |

`UcLogEntry` (200 bytes, an output array element under the output rule): `size u32`, `version u32`, `seq u64`, `tick
u64`, `command UcCommand` (176).

### 7.4 Not added

No environment-sample or capability array; no change to `uc_read`'s tiers.

### 7.5 Negotiation and compatibility

- The game uses a feature only when the library advertises its bit **and** the negotiated table's `size` covers every
  slot of the feature; otherwise legacy sessions only.
- Tests: an old client (a table prefix without F9's slots) runs unchanged on the new library; the new game against a
  table without them takes the legacy path; both merge-order outcomes compile-asserted by slot offset; every slot's
  invalid-argument cases; an **oversized** `UcContentItem` (the prefix written, the tail zeroed, `size` set) and an
  undersized one (`UC_INVALID`); a generation above `u32::MAX` (register: `UC_INVALID`; retire: no handle, `UC_OK`); guard
  bytes around every output for every outcome; each slot under a wrong FP mode (`UC_BAD_FP_MODE`, nothing written).

## 8. Interface contracts (Part A)

### 8.1 What WP-F8 Part B gets from Part A

| WP-F8 needs | F9 Part A provides |
| --- | --- |
| The game's session loading the scenario bundle (PR 4) | §2, with the `actor` and `interior` sections once WP-F8 PR 1 writes them |
| Placed ships' identity (PR 4) | §3: `FUCShipIdentity::Incarnation(placement)`, `PrimaryIncarnation()`, `OnStamped`, `OnGone`; pad-spawned ships from PR 2 |
| Incarnation-keyed seat and flight-control resources with each seat's pose ordinal and pilot flag (PR 3) | §4, §7.1: a handle per incarnation, seat rows `(UC_SHIP_SEAT, index = local pose ordinal, pilot)`, ids `(h << 24) \| index`, `ShipFlight(h)`; the pilot flag from the `interior` seat row when present, else the game's seat record matched by port path to the pose id (Declared bridge, §11). `UC_SEATING`'s seat `(ship, generation, pose)` is the handle's ship and generation and the row's index. WP-F8's test catalog is replaced by this shape |
| Reclamation within B4's caps (B4) | §4.4–§4.7: retirement and detach remove everything under a handle at once; F9-owned memory measured in PR 1; the whole registrar gated in B4's hour proof with F9's churn included |
| Exact or reconciled outcomes for door orders and lift calls | §3.2: reconciled on a ship lane that also carries demands; exclusive only for identity requests |
| Real-pack replay logs (r5-20) | §6: the host-recorded command log with system commands, receipts, events and hashes; the replay injection shared with WP-F7 B-2 |

### 8.2 What WP-F7 Part B gets from Part A

The process-lifetime registrar and strict attachments with shared `UC_PAD` keys (§4.3), the identity path that
`UC_PAD_SPAWN` joins as an exclusive request (§3.2, §3.4), the content queries whose pad kind Part B fills (§7.2), and
the recording that its in-game route comparison uses (§6).

## 9. Tests and exit (Part A, PR 1)

Build: `cargo test --locked` on the changed crates with no warnings; the editor build of `UnrealCitizenEditor`;
`scripts/check_determinism.ps1` equal on both targets (unchanged rules; the arbitration corpus byte-identical; new
incarnation corpus files); `UnrealCitizen.Sim`, `UnrealCitizen.Grants`, the grant PIE tests and the scenario tests green.

**`ucsim` / `uc-rules`.**
- Layout asserts for `UcShipResource`, `UcContentItem`, `UcLogEntry`; §7's common rules and §7.5's cases.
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
- Retirement: ownership checked first (another attachment's incarnation: no-op, nothing touched); the incarnation still
  live → `UC_INVALID`; nothing held; a seat held (the holder's later release "not granted", pose walking); after the
  seat's lease **expired**; twice (no-op); a claim admitted before and decided after it denied.
- Strict attachment: `UC_SEAT`, `UC_LIFT`, `UC_POSE` refused; a foreign handle denied; shared `UC_DOOR`, `UC_PAD` and
  `UC_GARAGE` unchanged; **the switch** with a legacy seat held: released at the strict attach, the pose walking, the
  first strict claim granted at once.
- Detach of a strict attachment with seats held and a pad held: seats released, the pad kept fenced; a poisoned registrar
  → `uc_stop` returns `UC_POISONED`.
- The command log: a bound pilot claim, a release and a stale transition recorded with their `UC_PILOT` payloads; replay
  in an unbound session reproduces every receipt, event and hash; a ring too small for the reader → `UC_RESYNC` and the
  recording marked invalid.
- Content queries for kinds 1, 2, 4–7 against `uc_rules::Content` on the `phase1_route` bundle (ignored, archive) and a
  synthetic bundle with **two vehicles whose local seat ordinals overlap** (indices distinct, local ordinals and owners
  correct); an id longer than 4 KiB through `content_id` (a sizing call, then the id).
- **New arbitration corpus** (`arbitration-incarnation*.json`, Windows and Linux): two strict attachments registering
  the same `(X, 1)` (different handles, both pilot seats granted); a retired handle's delayed claim, write and release; a
  held seat retired; detach with seats held.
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
  a destroy `STALE` because the ship was reframed between submission and execution → resubmitted with the new fence and
  then `APPLIED`; **an older demand admitted for a later tick** (by the test transport) beside a destroy: the destroy is
  targeted after it and its lane receipt is still the destroy's.
- **An unknown outcome with a pre-existing live id:** X live from a placement the test hook created; a create of X
  injected with its lane receipt forced to another request's → `UCSIM_IDENTITY_INVARIANT`, **no destroy submitted**, the
  session closed fail-closed, no entity live after the close; and the reservation refusing a second placement of a
  reserved id.
- **Re-creation while a seat and a door are held:** both held on `(X, 1)`; teardown releases them; `(X, 2)` registered;
  delayed old-incarnation operations — a seat claim and a door write on the old handle (denied), a demand with the old
  pilot epoch (`STALE`), a destroy naming generation 1 (`STALE`), a quantum order with the old epoch (`STALE`) — and
  `(X, 2)`'s seat, door (at its authored rest) and pilot unaffected; again with the old seat still held at the destroy
  (retirement releases it; the same actor claims `(X, 2)`'s seat at once).
- **Restart** (one game instance): `/sim/restart` with `(X, 1)`'s seat held: the close's status `UC_OK`, the seat released
  by detach, the registrar alive, the new session's `(X, 1)` registered under a **larger** handle, the claim granted at
  once, an old-handle claim from the stale cache denied; with the seat's lease expired before the close, the same.
- **Legacy-to-strict replacement:** the legacy session's actor seated in a legacy seat at scenario start; the bundle
  session opens; the legacy seat is released at the strict attach and the actor claims a strict seat at once.
- **Overlapping sessions:** two PIE clients each place `(X, 1)`; each claims its own pilot seat; one retires while the
  other's seat stays held; an environment door still races to one winner; and **an RPC-created strict Golem beside the
  prepared fleet ship** (§3.7): the fleet ship's seat local in each client, the Garage record still one winner.
- **Lanes:** a reconciled quantum order at `k`, a demand at `k` and another order at `k + 1` admitted together, each
  receipt matched; one lost across a resync reported "outcome unknown" and reconciled from `UcQuantum`; the audit
  reporting zero bypasses.
- **Negative controls** (§5): the raw submit, the forced legacy pose producer, the presentation-derived grant value.
- **`/sim/record`:** a PIE run with a pilot claim, a release and a stale transition recorded and replayed equal.
- **Close status** and a terminal session error failing grants closed.
- **Bundle:** a wrong digest, a missing file and a missing required section each refuse the scenario by code; the load
  off the game thread; private bytes with one and two PIE clients reported.

## 10. Register rows (Part A; `docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
| --- | --- | --- |
| Registrar lifetime | one per game process, created at module start (or first use) and destroyed at module shutdown; request counters for its lifetime | **Declared** (WP-F9 §2.1) |
| Incarnation handles | `h → (attachment, ship, generation)`, handles 1 … 2⁴⁰ − 1, never reissued; kinds `UC_SHIP_SEAT`/`DOOR`/`LIFT` (9–11 by the first-merge rule), ids `(h << 24) \| index`, `index < 2²⁴`; zero rows allowed; flight control `ShipFlight(h)` | **Declared** (WP-F9 §4.1; the requirement is WP-F1 §6's) |
| Authority by attachment mode | strict sessions read only handles, no floor, coalesce by `(ship, generation)`, no pilot transition before registration; legacy unchanged | **Declared** (WP-F9 §4.2; amends WP-F4 §3's mechanism) |
| Strict attachments | `UC_SEAT`, `UC_LIFT`, `UC_POSE` refused; own handles only; shared `UC_PAD`, `UC_GARAGE`, `UC_DOOR`; legacy `UC_SEAT`/`UC_LIFT` leases released at the strict attach | **Declared** (WP-F9 §4.3) |
| Retirement and detach | ownership and liveness checked first, absent a no-op; release and remove everything under the handle at once; detach retires a strict attachment's handles; poisoned → `UC_POISONED` and fail closed | **Declared** (WP-F9 §4.4–§4.5) |
| Incarnation caps | 65,536 live handles, 65,536 rows per registrar (`UC_FULL`); 256 rows per registration (`UC_INVALID`) | **Declared** (WP-F9 §4.7, §7.1) |
| Lane classes | exclusive (create, pad spawn, destroy: last on the lane, alone until resolved), reconciled (orders), latched (demands) | **Declared** (WP-F9 §3.2; amends WP-F1 §6) |
| Requested ids | the player's fleet ship `FleetShipId("you", class)`; other placements `Id("placement", "<scenario>/<id>")`; ad hoc 64 CSPRNG bits, at most 4 draws; reserved across producers until `Gone` | **Declared** (WP-F9 §3.1) |
| Unknown create outcomes | impossible in a working session; a broken invariant or terminal error closes the session fail-closed | **Declared** (WP-F9 §3.4; meets WP-F1 §6) |
| Transitional local ships | in a bundle session before PR 2, Unreal-placed ships are local for seats, doors and lifts; Garage records and pads shared | **Declared** (WP-F9 §3.7) |
| Session seed | `toy_config.seed` | **Declared** (WP-F9 §2.3) |
| Command log | host-recorded executed commands, opt-in ring 1 to 1,048,576 entries, gaps reported | **Declared** (WP-F9 §6) |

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
| Retirement releases held ship leases at once | 4.4 | teardown with a seat still held; a session close | the holder stands; its later release is "not granted", walking | §9 |
| Poisoned registrar fails the instance closed | 4.5 | a panic inside the registrar | no replacement session until the process restarts | §9 |
| 256 rows per registration | 7.1 | a ship with more seats, doors and lifts | its placement fails by name | §9 |
| Pilot flag from the game's seat record until WP-F8 PR 1 | 8.1 | a seat whose port path matches no `Seat` pose | no row for that seat; reported | §9 |

## 12. Contracts Part A amends (PR 1)

| Document | Change |
| --- | --- |
| `WP-F0-phase1-plan.md` row F9 | scope adds `crates/ucsim` (registrar, session, host, slots, log), `uc-rules/src/grants.rs` (handles, ship kinds, strict attachments, retirement, detach, the switch) and `game/…/Private/Sim/` (one session, ledger, queue, record) beside `Private/Flight/`; Part B's dependencies on WP-F7 Part A and WP-F8 PR 2; the exit wording unchanged |
| `WP-F1-entity-registry.md` §6 | the three-class lane rule replaces "one outstanding request per lane" (§3.2); the identity items marked done with RPC-created ships |
| `WP-F4-flight-rules.md` §3 ("Trusted input") | strict sessions read `ShipFlight(h)` only, no floor, `(ship, generation)` coalescing, no transition before registration; legacy unchanged |
| `WP-N5-fenced-grants.md` (N5a contract, "Persistent keys", Integrations) | the process-lifetime registrar; handles and ship kinds; strict attachments (no `UC_POSE`), the legacy-to-strict switch, retirement and detach; the transitional local ships in bundle scenarios; legacy sessions unchanged |
| `docs/04-persistent-universe.md` §3, §4 | one bound session per game instance; the three capabilities, seven slots, three resource kinds and three records with the merge-order rule; `uc_stop`'s `UC_POISONED`; §10's rows |

# Part B — reserved design (PRs 2–4), re-reviewed before PR 2

Part B stays as written below, with review r3's open findings listed against it (§23). It is re-reviewed after Part A
has merged and after WP-F7 Part A and WP-F8 PR 2, against what they built. Section references inside Part B point to
Part A (§2–§7) or to Part B (§13–§23).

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
`present`, and `record` (§6).

## 18. Presentation independence (PR 2, extended in PR 3)

One intent log through §14.2's transport, run at 60 and 30 fps, with collision and interpolation off, and with `D` = 0
and 2, gives the same recorded command log (§6) and state hash at every tick of the window; a test-only presentation
leak into a demand makes the runs diverge, the first differing tick and command named.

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
  owner: `D` = 1 (default), 2, and 0 with extrapolation; they vary presentation only. **Recorded:** command logs and
  hashes, §19's series, the owner's verdicts in the owner's words. A scripted baseline first.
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
  substitute-model publication stream through the presenter and the thruster mapping; independence and its leak control.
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
measurement; the 60 Hz row's outcome.

## 23. Part B: open items (review r3), to resolve at its re-review

| # | Finding (Astra r3) | Intended direction |
| --- | --- | --- |
| 10 (part) | the HUD cannot select the nearest usable pad from canonical data | Part A fixes the pad record's frame-local pose (§7.2); PR 2 fills kind 3 from WP-F7's content and the HUD selects by that pose and `UcPad`; test two usable pads in one environment |
| 11 | the deterministic window and the full route need different grant schedules; live setup resolves on frame-rate-dependent ticks | the independence test starts from a recorded initial tick and state with fixed ids and a bounded submission window within the host's 128-command capacity; the route compares its recorded live run (§6) against replay, or uses a tick-addressed grant transport; the migrated-Golem exit depends on WP-F8 PR 2 and the bot comparison on WP-F7 Part B's witness and replay facility |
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

Rounds 1 and 2 refer to the brief's section numbers before the Part A / Part B split.

| Round | Reviewer | Findings | Outcome |
| --- | --- | --- | --- |
| 1 | Terra (`out/review/f9-brief-terra1.md`) | 13 (6 P1, 7 P2); verdict revise | Revised (r2), each finding checked against the code at `0616667` and answered by a design change. **1** incarnation keys now include the registrar's **attachment serial** (minted at attach, never reused per registrar), so a restarted session's `(X, 1)` and a concurrent PIE session's `(X, 1)` have different keys; registration, strict actors and retirement are scoped to the caller's attachment (one session cannot retire another's); shared races stay explicit (pads, Garage records, environment doors, legacy sessions); restart, overlapping-session and delayed-operation tests (§3.6, §13 PR 1). **2** confirmed: `Grants::release` (and expiry through it), `renew` and `record` index `self.seats[&id]`; retirement now denies new claims at once but keeps the seat metadata until the release or expiry has cleared the pose and flight control; tests for release and for expiry (§3.6). **3** ids reserved across all producers; ownership only from a matched receipt; an unknown outcome is `Unresolved`, kept reserved and never destroyed; a test with a pre-existing live id (§3.1, §3.4). **4** PR 1 made independent of WP-F7: its pre-F7 contract (only RPC ships get identity, no pad kind, no pad ids or `IN_PAD_VOLUME`), the pad kind and every pad test moved to PR 2 (Deliverables, §9.2, §13). **5** the deterministic tick-addressed scripted transport (lead, batch order, `sample_ns` 0, grants outside the window, stalls) separated from the live sampling policy, which is tested on its own at 60–8 fps with an adaptive hold (§4.1, §4.2). **6** §6.2 specifies the arithmetic: the rules' row-5 matrices in 128-bit integers, the row-9 up-carry innermost first in 256-bit, the whole-metre offset subtracted exactly before any binary64; a canonical reframe's carry error is shown as a declared, logged snap; tests against 256-bit oracles at large rotated offsets and at the Hurston and arrival crossings (§5.3, §6.2). **7** levels whose transform relative to the anchor changes with time are hidden and counted (none on the route), constant ones posed per anchor change, the sun updated per frame as a movable light; a synthetic test (§6.4, §6.5). **8** only the player's fleet ship uses `FleetShipId`; other placements get stable per-placement ids; Garage conflicts refused through the reservation; repeated-class and Garage tests (§3.1). **9** WP-F7's merge-order rule: fixed bits, slots and record versions allocated at first merge with both outcomes stated; callers check capability and table size; common validation and the FP-mode no-output rule for every slot; old/new client tests (§Numbering, §9). **10** ids through a sized `content_id` copy; no new admission limit (§9.2). **11** the 30 Hz variant removed; the owner's assessment recorded; no attribution to the tick rate; inconclusive stays open until a controlled experiment or an owner decision (§12). **12** PR boundaries: the HUD's substitute-model half in PR 3, F1 §6 marked done per PR, deferred items named (§13, §16). **13** the lane queue is the only submission path (session submit private), typed canonical provenance, a run-time audit of command events, and two negative controls (§8) |
| 2 | Terra (`out/review/f9-brief-terra2.md`) | 11 (4 P1, 6 P2, 1 P3); verdict revise | Revised (r3), each finding checked against the code at `0616667` (`session.rs:52–74`, `host.rs:293–299`, `grants.rs:232`, `registrar.rs:250–257`) and answered by a simplification. **6** (taken first) the truncated hash replaced by a **registrar-allocated incarnation handle** (a counter from 1, never reissued) with new resource kinds `UC_SHIP_SEAT`/`DOOR`/`LIFT` and ids `(h << 24) \| index`: a bijection in its own namespace, so no collision policy is needed (§3.6, §9.1). **1** registered ships use `ShipFlight(h)` with no pilot floor (a new handle starts at epoch 0) and coalesce pending transitions by `(ship, generation)`, an old generation's executing `STALE`; legacy ships unchanged; a test with three old-key handoffs, a queued old transition and the old lease held (§3.6, §13 PR 1). **2** `Registrar::detach` now retires every handle of a strict attachment, releasing held ship seats (pose walking) and their flight control; busy (blocking lock, never `UC_BUSY`), failed (poisoned registrar: the instance fails closed) and expiry-first outcomes defined; restart tested after release and after expiry (§3.6). **4** retirement now releases everything held under the handle and removes it at once, so only live handles hold memory; delayed operations fail on a handle that no longer exists and is never reissued; caps (65,536 handles, 65,536 rows inside WP-F8 B4's, 256 per handle) and a 4.5 MiB byte bound; the hour-long same-session churn test with row and byte counts at every tick (§3.6, §13 PR 1). **3** the ABI has one lane per ship, so lanes carry three classes: exclusive identity requests (create, pad spawn, destroy: exact `uc_lane_receipt` recovery), reconciled orders (quantum, reframe, doors, lifts: matched from publications, else reconciled from state, as WP-F8 §7.3 allows) and latched demands; the scripted stream interleaves orders and demands with the full lead, identity requests outside the window; tested (§3.2, §4.2). **5** WP-F1 §6 is met as written: in a working session an exclusive request past its target always has its own lane receipt, so an unknown outcome is a broken invariant or a terminal error, and either closes the session fail-closed (nothing destroyed on a baseline, nothing left live); no amendment to F1 or F0; the pre-existing-live-id test kept (§3.4). **7** same-instant poses are only available to a white-box test: the game now blends the crossing tick like any other (tick instants exact), bounds the carry error by the links' bound without measuring it, and the test compares the rules' end-of-tick old-frame position with the published new-frame one at the same tick, with stationary, fast and rotating crossings (§5.3, §13 PR 2). **8** cross-subtree placement specified: both sides up-carried to the common ancestor with the rules' arithmetic, cancelled exactly, the difference rotated down by the transposed integer matrices; bound about 0.4 mm within 200 km; sibling tests against an oracle and the 2 cm target (§6.2, §13 PR 3). **9** `/sim/record` moved to PR 1, used by PR 2's independence test and PR 3's route (§10). **10** latency measured on live demands only (`/sim/flight/input`), from the real sample time to the end of the first frame showing the effect, `D` counted once, the scripted lead reported apart (§11.3). **11** `content_id`'s `UC_TOO_SMALL` and the zero-capacity sizing call made the explicit exception to "failure writes nothing", with guard-byte tests for every outcome; the 256-row bound registered, justified and a larger ship's placement refused by name (§9, §9.1, §14) |
| 3 | Astra (`out/review/f9-brief-astra3.md`) | 18 (8 P1, 9 P2, 1 P3); verdict revise | **Split** (r4, the coordinator's decision): Part A = PR 1, designed for implementation; Part B = PRs 2–4, a reserved design with its open items in §23. Each Part A finding was checked against the code at `0616667` (`world.rs:599–607`, `UCGrantSubsystem.cpp:231–237` and `:936–948`, `UCScenarioSubsystem.cpp:248`, `SCGarageSubsystem.cpp:709`, `registrar.rs:69`, `host.rs:293`, `:338`) and answered by a design change. **1** per-kind recovery tables (§3.4): a destroy `STALE` with the same generation live is resubmitted with the baseline's fence, a recovered destroy `APPLIED` retires and releases the reservation even when the tombstone publication was lost, a refused create goes `Failed → Gone` at once; tested across resync. **2** an exclusive request closes its lane and is targeted after every command already admitted there, so its lane receipt is always its own; tested with an older demand targeting a later tick; the three-class queue recorded as an amendment of WP-F1 §6 (§3.2, §12). **3** authority by attachment mode first: a strict session reads only its handles and gives an unregistered ship no pilot transition, so no legacy `FlightControl(ship)` epoch can reach it; every ship in a bundle session is strict; retirement refused while the incarnation is live; tests revised (one actor per attachment) and a legacy holder beside a delayed registration added (§4.2, §4.4, §9). **4** the registrar lives for the game process and is never destroyed while it runs, so handles and request ids are never reissued; a strict attach first releases the actor's legacy seats and lifts; close returns a status and a poisoned detach fails the instance closed; single-instance restart and legacy-to-strict tests (§2.1, §2.2, §4.3, §4.5). **5** retirement keeps no history (ownership and liveness checked first, absent a no-op); F9-owned structures measured in PR 1 from their real container costs; the whole registrar gated in WP-F8 B4's hour proof with F9's churn and the extra flight lease (§4.4, §4.7). **6** the host records every executed command's bytes, system commands included, in an opt-in ring read by `log_read` with gap detection; `/sim/record` replays a bound pilot claim, release and stale transition (§6, §7.3). **7** the legacy pose producer is off for strict attachments and the registrar refuses `UC_POSE` from them; a negative control forces it on and checks the registrar's pose and admissions as well as the hashes; the grant audit added (§5). **8** an explicit transitional policy: in a bundle session before PR 2, Unreal-placed ships are local for seats, doors and lifts (Garage records and pads stay shared), the N5 behaviour that changes is stated, and a class without a vehicle section stays local; tested with an RPC Golem beside the prepared fleet ship in two PIE clients (§3.7). **9** `u64` generations on the new slots; `UcShipResource` a fixed plain input array; `UcContentItem` and `UcLogEntry` under WP-F1's output-prefix rule; oversized-output and above-`u32::MAX` tests (§7). **10** (Part A) seats carry their vehicle-local pose ordinal beside the query index; the pad record's frame-local pose fixed now; zero-row registrations valid; a two-vehicle overlapping-ordinal test (§2.4, §4.1, §7.2). **18** (Part A) handles are 1 … 2⁴⁰ − 1 with the next allocation `UC_FULL`; per-call shape limits `UC_INVALID` (257 rows) and capacities `UC_FULL`; the Gladius's 256-row evidence from its own pack (§4.1, §7). **10** (rest), **11–17** and **18** (rest) are Part B's open items (§23), each with its intended direction |
