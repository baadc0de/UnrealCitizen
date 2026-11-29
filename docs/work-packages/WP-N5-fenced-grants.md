# WP-N5 — Fenced grants for exclusive actions

**Goal:** no exclusive action (seat, door, pad, Garage retrieval, flight control) is ever decided locally. Audit every
place that decides one today and route it through a fenced grant with an effective tick and an idempotent receipt,
served in Phase 0 by a **shared in-process test registrar**. Phase 0 of D20; gate **Authority**
(`docs/04-persistent-universe.md` §6). Depends on WP-N1 (sessions) and WP-N2 (corpus).

## Inputs

- `docs/04-persistent-universe.md` §2.3 (pessimistic claims), §3 (receipts); `docs/pu/studies/astra-ffi-review.md` §4.1.
- Today's local decisions (cited in the review): `game/Source/UnrealCitizen/Private/SCGarageSubsystem.cpp:445-484`
  (bay occupancy by scanning local actors), `plugins/SCBridge/Source/SCBridge/Private/SCFirstPersonCharacter.cpp:208,666`
  (door sensors and door orders), `SCSeatRuntime.cpp:294-298,461-471` (seat entry disables CMC locally),
  `SCShipLinkDoors.cpp`, `SCShipLinkSubsystem.h:72` (the player is `"you"`).
- Orrery's lease semantics: `out/orrery/crates/orrery_persistd/src/lease.rs` (claim kinds, fencing, TTL),
  `docs/adr/0007-authority-and-leases.md` (both in the Orrery clone).

## Scope

1. **Audit:** a table of every local exclusive decision in the game and the shared plugin, with file:line and the grant
   it becomes.
2. **Grant model** in `uc-rules`: claim, grant or deny with epoch and effective tick, release, expiry; idempotent by
   request id; stale epochs rejected. Pure Rust, so the same arbitration runs in the Linux corpus.
3. **Shared test registrar:** one registrar object per process (in `ucsim`), passed to each session through `Config`, so
   the sessions of several PIE clients in one editor process arbitrate through the same registrar over an in-process
   channel with a configurable delay. The `persistd` registrar replaces it in Phase 2 behind the same interface.
4. **Integrations** (each requests a grant and acts on the receipt; one round trip of latency is accepted):
   - seats: a seat grant changes membership, movement mode and pose epoch atomically; late walking samples from the
     old epoch are discarded; the **pilot seat grant carries the flight-control lease**;
   - doors and Ship Link door orders;
   - pads and Garage retrieval: a pad reservation grant before a ship is placed on a bay.
5. Reserve a contact-group claim kind for later ship-to-ship contact.
6. Arbitration corpus: the race cases below as WP-N2 corpus entries, run on Windows and in Arch.

## Audit (N5a)

Source locations refer to `2a5c9fa`. In this table **Bridge** means
`plugins/SCBridge/Source/SCBridge/Private/` and **Game** means `game/Source/UnrealCitizen/Private/`.
Keys in the grant column are persistent resource IDs. UE array indices, actor pointers, display names and transforms
are local lookup inputs. N5b must map them to the same ID in each game instance.

| Local decision or entry point | Current source (file:line) | Grant or fenced write for N5b |
| --- | --- | --- |
| Select seat route, check access conditions, start entry and take movement away from CMC | Bridge `SCFirstPersonCharacter.cpp:614,648`, `SCSeatRuntime.cpp:186,253,279,294,335` | Claim the seat. Install seat membership, ship frame, seated mode and new pose epoch at the effective tick. |
| Decide that the exit is clear, return to the seat on obstruction, restore collision/walking, stop on vehicle change or teardown | Bridge `SCSeatRuntime.cpp:392,402,445,453,466,475,602,621`, `SCFirstPersonCharacter.cpp:556,691,913` | Release with the held seat fence. Keep the seated view until the release succeeds. Tag subsequent walking samples with the returned pose baseline. |
| Infer who controls a vehicle from the local occupied role | Bridge `SCSeatRuntime.cpp:95,133,242,248`, `SCFirstPersonCharacter.cpp:596,604`, `SCViewerAutomation.cpp:187` | Use the driver role from the seat catalog. Pilot entry acquires ship flight control in the same transaction. Flight input uses its ship fence. The current runtime exposes the role and has no player flight integrator. |
| Open/close seat gateway doors during entry, abort or retry on a local failure | Bridge `SCSeatRuntime.cpp:361,374,381,543,551,558` | Door grant per gateway target. Sequence the seat animation using the terminal outcomes. |
| Player proximity opens a sensed door and the local timer toggles it shut | Bridge `SCFirstPersonCharacter.cpp:208`, `SCExploration.cpp:441,455,461` | Door target with the observed door epoch. Multiple sensors and players contend for the same door. |
| Aim at a panel or rig, choose lock/unlock or open/close from local state, issue order | Bridge `SCExploration.cpp:365,424`, `SCShipLinkDoors.cpp:482`, `SCFirstPersonCharacter.cpp:662,666` | Resolve the intended door action against its granted state. Panel picking supplies an intent. |
| Ship Link single/group door commands and secure-ship from UI and RPC | Game `UI/ShipLink/SCShipLinkModel.cpp:77,93`, `SCShipLinkRpc.cpp:156,172,178`; Bridge `SCShipLinkSubsystem.cpp:134,141` | One request and terminal per affected door. UI, RPC and manual controls consume the same outcome. |
| Infer owner from local player/pairings and qualify inside egress, locks, cargo use and pending secure | `plugins/SCBridge/Source/SCBridge/Public/SCShipLinkSubsystem.h:72`; Bridge `SCShipLinkSubsystem.cpp:13,55,79,84,95,106,114`, `SCShipLinkDoors.cpp:371,377,397`; Game `Cargo/SCCargoScenarioApply.cpp:426,435,445` | Actor-bound door or Garage request. Carry owner/access and occupancy evidence into the decision. Scenario ownership seeds the world. |
| Start fragment, unlock for cargo, propagate or reverse target on linked doors, choose gangway stop | Bridge `SCExploration.cpp:234,257,276,296`, `SCShipLinkDoors.cpp:196` | Fence each affected door target, including linked leaves. Present the granted movement and stop. |
| Close and lock exterior doors after local blocker scan, lock after animation, restore cargo locks | Bridge `SCShipLinkDoors.cpp:217,358,408,432,458,465`; Game `UnrealCitizen.cpp:96` | Same door fence for the delayed completion. Recheck occupancy and cargo use before committing close/lock. |
| Cargo and environment access select a clearing clip, temporarily open an owner's door and reapply access | Game `Cargo/SCCargoDiscovery.cpp:118,197,271`; Bridge `SCEnvironmentAccess.cpp:230,244,296,301,336` | Cargo's door request uses the same lease as a Ship Link order. A delayed relock or reapply must still hold its fence. |
| Lift carriage, node, floor panel and console drive linked doors, including automatic arrival/departure and reset | Bridge `SCLift.cpp:249,283,300,306,384,420,576,594`, `SCVehicleLifts.cpp:93,116,178`, `SCLiftCommands.cpp:72,79,87` | Issue door requests on behalf of the lift. Lift state and interlocks supply the requested targets. |
| Batch/console door play, direct toggle and vehicle reset can override the current target | Bridge `SCLightControl.cpp:167,176`, `SCViewerAutomation.cpp:342`, `SCVehicle.cpp:605,607`, `SCExploration.cpp:201` | Route game-world debug orders through the door fence. Initialize from the pack at world creation and rebuild from granted state on resync. |
| Decide inventory eligibility, already-in-hangar, busy and floor/bay retrieval from local settings, actors and a single pending job | Game `SCGarageSubsystem.cpp:328,336,432,445,451,457,509`, `UI/Garage/SSCGarage.cpp:342`, `SCGarageRpc.cpp:94` | Garage retrieval grant keyed by the persistent fleet ship. Hold it through completion or failure. |
| Find bay, scan local bounds for an occupant, choose primary vs. copy, authorize and confirm eviction | Game `SCGarageSubsystem.cpp:34,461,464,478,484,489`; Bridge `SCEnvironment.cpp:103`, `SCHangarWaypoints.cpp:96` | Claim the pad by its authored ID before placement. Validate the confirmed occupant under the current pad fence. Storing that ship also requires its fleet grant. |
| Start primary load, spawn at bay or search for a clear floor spot, commit the asynchronous placement | Game `SCGarageSubsystem.cpp:493,504,506,571,584`; Bridge `SCViewerSubsystem.cpp:1040,1049`, `SCVehicleInstances.cpp:165,190,704,853,879,882` | Fenced retrieval and pad reservation for bay placement. Revalidate both on completion. Floor retrieval also needs a fleet grant and a conflict-free destination. |
| Store/despawn based on local owner, player aboard, cargo transfer and instance ID | Game `SCGarageSubsystem.cpp:26,514,525,535,537`, `UI/Garage/SSCGarage.cpp:355`, `SCGarageRpc.cpp:105`; Bridge `SCViewerSubsystem.cpp:1054` | Fenced Garage operation on the ship. Release its pad after the authoritative store succeeds. |
| Generic spawn/despawn RPC and scenario spawning bypass the Garage front end | Bridge `SCRpcSubsystem.cpp:637,641,837,839`; Game `Cargo/SCCargoScenarioApply.cpp:427,435` | During shared play, any placement/removal of a fleet ship must honor the same ship and destination grants. Prepare-time layout supplies initial state. |

The cargo planner also reserves boxes and grid cells (`Cargo/SCCargoSubsystem.cpp:444,456`,
`Cargo/SCCargoJobs.cpp:273,283`, `Cargo/SCCargoRetarget.cpp:99` under Game). These belong to future cargo
transactions. Their active-transfer predicate already affects the Garage and door decisions above.

## N5a registrar contract

ABI v2 adds a process registrar token and persistent actor to `UcConfig`. The process owner calls
`registrar_create(delay_ticks, seats, count, &token)` once, copies the token into each live or offline client
config, and destroys it after the last session is destroyed. The seat catalog maps a persistent socket to its ship
and pilot role. One active session can submit for a given actor. All sessions on a token share one clock mode.
The zero-token, zero-actor config runs the isolated N1 fixture and its original checkpoint/corpus contract.

- Use `grant_submit` on an attached session for claim, fenced use or release. An exact retry of
  `(actor, request_id)` returns the original admission, including the observed epoch, admission tick and due tick.
  Reusing the ID with a different payload is invalid. `UC_BUSY` and `UC_FULL` leave the request unadmitted.
- Read `grant_read(session, kind, resource, actor, request_id, &view)` for one coherent resource and actor
  baseline plus the immutable terminal receipt. Request zero reads state alone. A zero terminal indicates
  that the requested outcome is unavailable. Each admitted request resolves to `UC_GRANTED` or `UC_DENIED`.
  Release and fenced use report `UC_GRANTED` on success. A pilot claim also returns the ship ID and its
  flight-control epoch in that same receipt. Recover a lost acknowledgement by retrying and reading its ID.
- Resource epochs start at zero. Claim, release and expiry advance them. Use requires the current holder and
  fence. The synthetic actuator stores an integer target, and a walking sample stores frame-local X in mm.
  Actor pose epoch starts at one and changes on seat entry, exit and expiry. The synthetic transition installs
  the new frame origin. N5b supplies the actual socket/frame mapping and presentation.
- The bounded FIFO serializes first admissions. Requests due together resolve in channel order after expiry
  at the sealed tick. Live clients drive one monotonic registrar clock. Offline clients advance to the maximum
  of their absolute tick positions, so stepping three clients once advances one arbitration tick. Late clients
  attach at the current registrar tick. Delay zero and one both deliver at the next seal.
- Stop or detach seals queued requests for that actor as denied. Held leases remain fenced until release or
  expiry. The registrar retains admissions and terminals throughout its lifetime, including reconnects.
  Single-session checkpoint/restore, N1 corpus execution and N1 toy command submission return `UC_UNSUPPORTED`
  on attached sessions. N5 baselines and receipts are read through `grant_read`.
- The corpus in `crates/uc-conformance/corpus/arbitration*.json` drives two offline clients and an observer
  through the ABI. Every tick checks the three views against one another and the reviewed lease and pose fields.
  Divergences name the tick, entity, field and build. State hashes cover the observed lease and both
  actor poses in key order. Receipt hashes cover admissions in send order and then the terminal results,
  including the secondary fence for pilot claims. Words are little-endian u64, with signed values in two's
  complement. N2's bot output and Windows/Arch comparison include all five traces.

The pure state machine is original Rust, informed by Orrery's strong CAS and expiry semantics. The Phase 0
transport keeps the request ledger in memory. Phase 2 supplies durable decisions and acknowledgement retention
behind `ucsim::registrar::Registrar`. The TTL and timing assumptions are in the §4 register.

## N5b Unreal contract

Revised after Codex Terra's review of PR #84 (`out/review/n5b-terra.md`, "do not merge"). Each finding is answered in
`viewer/verification/WP-N5.md`, "Review fixes".

### Extension point (shared plugin)

`plugins/SCBridge/Source/SCBridge/Public/SCGrants.h` declares `ISCArbiter`:

| Call | Contract |
| --- | --- |
| `Claim` | Held once granted and renewed by the arbiter; `OnLost` runs once if the lease is lost anyway. |
| `Release` | Releases with the held fence. The outcome carries the authoritative pose (`bSeated`, `PoseEpoch`), also for a release refused because the lease had already gone. |
| `Use` | Sets a held resource's value under its fence (a lift's target stop). |
| `Write` | One atomic fenced write of an unheld resource's value (`UC_SET`) at the epoch observed now (a door's target). |
| `Holds` / `Verify` | `Holds` is the cached state. `Verify` reads the registrar now, for commit points. |
| `IsPending`, `Read`, `RegisterSeats` | A request not yet decided; the resource's state; seat mappings as a ship is placed. |
| `Abandon`, `Releaser` | Forget a request in flight (its callback never runs; a claim it grants is released at once). The releaser is a cleanup handle that releases or abandons a key through the arbiter that granted it, whatever object asked for it is gone by then. |

An outcome is `bGranted` only when it is granted and still current when it is read:
- **Claims.** The requester holds the resource under the terminal fence, not expired. Otherwise the outcome is
  `bSuperseded` (an expired grant another actor took) and is never held.
- **Writes.** No later write has won. Otherwise the outcome is `bSuperseded`, and the current value is in the outcome.
- **No decision.** `bUnknown` when no decision will come (the session closed, or grants are unavailable).

`SCGrants::For(world context)` returns:
- the application's arbiter for that world;
- in a game with shared grants configured whose session did not open, the **denying arbiter**: every request is
  refused inside the call with `bUnknown` (fail closed);
- otherwise (the viewer, commandlets, `-UCNoGrants`) the **immediate arbiter**, which grants inside the call. The viewer
  behaves as before N5b, in the same frame.

The plugin knows no registrar and no game code.

### Persistent keys

`SCGrants::Id` is 64-bit FNV-1a of `kind:key` (lower-case UTF-8, never zero). A ship's id is assigned **once, at
placement**, and kept for the actor's lifetime (`ASCVehicle::GrantShipId`). Seat, door and lift keys derive from it.

| Resource | Key |
| --- | --- |
| Ship (`ShipId`) | The id its placer gave its instance (`USCViewerSubsystem::SetPlacementShipId`). The Garage and a scenario give a fleet ship `FleetShipId(owner, entity)`, the same in every game instance. A ship spawned ad hoc gets its entity and ordinal when first asked (local to that instance's history). An environment uses its request path. Later spawns, removals and owner changes do not change an assigned id. |
| Seat | Ship id and the seat's port path |
| Door | Ship id, the door rig's port path (else its owner entity), fragment and joint |
| Lift | Ship id, the lift's interior and entity id |
| Pad | Environment request path and the ship elevator part's name (`FSCEnvironment::FindShipBay`) |
| Garage (fleet ship) | Ship Link player and entity |

Door values encode the granted state: `1 + open + 2 × locked`. Zero means never written. A lift's value is
`1 + target stop`.

### Game arbiter

`UUCGrantSubsystem` (`game/Source/UnrealCitizen/{Public,Private}/Sim/UCGrantSubsystem.*`) is a game-instance subsystem
and the provider for its worlds. `-UCNoGrants`, `-UCNoSim` and commandlets create none, and then the immediate arbiter
applies.
- **Registrar.** The first instance creates the process registrar (`uc.Grants.DelayTicks`, default one tick). The
  last one destroys it.
- **Session.** Each instance attaches one live session as actor `1 + PIE instance`. Request ids increase per actor
  for the registrar's lifetime.
- **Open failure.** A session that fails to open is logged as `UCGRANT_FAIL_CLOSED`, raises the `/state` anomaly
  `grant_session_failed`, and makes the instance's worlds use the denying arbiter.
- **Ordering.** Requests are submitted in FIFO order. `UC_BUSY` or `UC_FULL` keeps the rest for the next frame.
- **Outcomes.** They are read at the `TG_PrePhysics` latch, ahead of the seats, doors and lifts that act on them.
  - Each request's terminal is handed out once. Duplicates are counted by request id over the session's lifetime.
  - A claim or write whose registrar state has moved on is delivered as superseded.
  - A release refused while the actor still holds the resource is released again under the current fence.
  - Closing the session hands every undecided request's caller `bUnknown`.

ucsim gains these for N5b. The ABI stays v2. `UcApi` is 296 bytes.
- `UC_RENEW` (`UC_CAP_RENEW`): renewal.
- `uc_registrar_seats` (`UC_CAP_SEAT_CATALOG`): seat mappings added while the registrar lives. The same mapping again
  is accepted; a conflicting one is refused.
- `UC_SET` (`UC_CAP_SET`): one atomic fenced write of an unheld resource at the current epoch, which it advances.
- `UC_LIFT` (`UC_CAP_LIFT`): a lift carriage as one claimable resource (`Resource::Lift`).
- Several registrars per process, each named by its token (a `/sim/corpus` run beside the game's registrar).

### Integrations

- **Seats (`FSCSeatRuntime`).**
  - **Entry.** The seat is claimed once the clips are loaded and the weapon is holstered (phase `Claim`, prompt
    *Requesting seat…*). The grant installs membership, seated mode and the new pose epoch at its tick, and the
    character's movement leaves CMC in the frame the grant is latched (`Begin`).
  - **Denied or superseded.** The character stands back in walking (`SEAT_DENIED`).
  - **In-flight claim.** The cleanup handle is taken at the claim. If the entry stops, or the vehicle or the character
    goes, while the claim is in flight, it is abandoned and released if it turns out granted.
  - **Exit.** The seat is released with its fence after the exit clip (phase `Release`). Walking resumes on a
    confirmed release, or on a refused one whose authoritative pose is already walking (the lease had expired). A
    refused release while still seated keeps the seated view and releases again. An unknown outcome is the teardown
    path. Teardown (`Stop`) releases through the cleanup handle and does not wait.
  - **Lost lease.** The character stands up (`SEAT_LEASE_LOST`).
  - **Pilot.** The driver-role grant carries the flight-control fence (`GetSeatGrant`).
  - **Taken seat.** A seat held by another actor shows *Seat occupied*.
- **Walking samples.** The local first person's frame-local X in mm goes at 20 Hz (`uc.Grants.PoseEveryTicks`) on
  its pose epoch. A sample still queued under an older epoch is dropped. One in flight is denied.
- **Doors (`ASCVehicle::OrderShipDoor`, `FencedDoorPlay`).** Every write of a door's state is one atomic `Write` of
  its target, queued per door in order.
  - **Orders** check their refusal when queued and again when granted.
  - **Plays** are cargo and environment-access opens and closes, cargo relocks, doors an interaction delivers, and
    `sc.Doors.Play` in a shared game. They play when granted.
  - **Denied or superseded.** The door does not move; it presents the latest granted value. A write granted but not
    taken as written is corrected to what the door shows, at its own fence, so a later actor's write still wins.
  - **Covered:** first-person E, panels, door sensors and their timed close, seat gateways, Ship Link UI and RPC,
    secure-ship (the close, then the lock), cargo access opens (`SCEnvironmentAccess`), cargo closes and relocks
    (`RestoreCargoDoorLocks`), interaction deliveries, and the debug batch.
  - **Presentation.** The arbiter reads every door of the world's vehicles at 10 Hz and presents another actor's
    epoch (`ApplyGrantedDoorState`). After a pose reset (`PoseGeneration`) the granted states are presented again.
- **Lifts (`ASCVehicle::LiftInput`).** A press that reaches a lift, and the `sc.Lift.Call`, `Request` and `Doors`
  console orders, act under the lift's grant.
  - **Holding.** While the instance holds the grant an input acts at once. Otherwise it is queued and the lift is
    claimed.
  - **Denied.** The inputs are dropped, because another actor operates the lift.
  - **Under the grant.** The carriage's moves and doors are consequences under the grant. The holder publishes its
    target stop with `Use`, and the lift is released once it is idle.
  - **Presentation.** Another actor's target stop is requested locally (`ApplyGrantedLiftTarget`).
- **Garage (`USCGarageSubsystem`).**
  - **Checks.** Retrieval runs its checks first; refusals and the occupant's confirmation need no grant.
  - **Bay occupant.** It is the ship this Garage put on the bay under the pad's grant, else the one whose occupied
    bounds (`FSCEnvironment::OccupiedBounds`, which counts a prepared ship's attached level actors) meet the bay's
    top.
  - **Grants.** It claims the fleet ship, the pad for a bay placement, and the occupant's fleet grant. Each claim
    carries `OnLost`, and a denial releases what it got.
  - **Commit.** Before anything is stored or placed, all fences are read back (`Verify`), and the occupant must be the
    one the checks found; otherwise the retrieval is refused, "retrieve again". The occupant is stored under its fleet
    fence.
  - **Identity.** The ship's persistent identity is given to its instance before placement.
  - **Completion.** The placement stands only if the fences still verify and none was lost meanwhile; otherwise it is
    removed and the row reports why.
  - **While out.** Fleet and pad grants are held and renewed. A failed retrieval or a store releases them. A store
    verifies the fleet fence, or claims it first for a ship placed without the Garage (a scenario's).
  - **Rows.** `Retrieving` while waiting. A ship out with another actor shows `Unavailable`, *Out in another
    session*, and `held_by`.

### Lease renewal (provisional, §4 register)

The arbiter renews a held lease with `UC_RENEW` when 300 ticks (`uc.Grants.RenewMarginTicks`) of its 600-tick TTL are
left, so every 5 s, keeping the fence. This covers seats (a pilot's flight control with them), fleet ships, pads and
lifts. A renewal that is denied or answered under another holder or epoch, or a lease seen held elsewhere at the
30-frame check, is lost (`OnLost`). A game instance that stops renewing (closed, or stalled past 5 s) loses its leases
at expiry, as N5a specifies. A grant read after it expired is superseded and never acted on.

### Deferred, with the reason

- **Linked leaves** (`item_port_links`). They move under the source door's grant. Remote instances reproduce them
  when they apply the source door's state.
- **A lift's automatic return to its rest stop.** It runs on each instance from its own state (no input, no grant),
  as the carriage's idling.
- **Generic spawn and despawn RPC and scenario placement** (`/ship/spawn`, `/ship/despawn`, cargo scenarios). There
  are no shared ship entities in Phase 0; an ad hoc spawn's identity is local to its instance. Scenario ownership is
  not seeded as held; the first store claims it.
- **Cargo transactions** (box and cell reservations). Future work; their door writes are fenced as ordinary door
  writes.
- **Flight input under the flight-control fence.** There is no player flight integrator (Phase 1).
- **Presenting other actors' avatars and ships.** There is no entity replication in Phase 0. Agreement is on the
  grant state, the doors, the lifts and the UI (seat prompt, Garage row).

## Verification

- **Authority gate:** two PIE clients race for one seat, one pad and one Garage retrieval: exactly one winning grant per
  contested resource; every request gets its admission receipt and exactly one terminal outcome (granted or denied);
  a dropped acknowledgement and a retried request return the same outcome without a second grant; an old-epoch command after a handoff
  has no effect; the two clients' UI and an observer agree; the arbitration corpus gives the same receipts on Linux.
- Existing seat, door and Garage automation still pass in single player.
- N5b's runs and numbers: [`viewer/verification/WP-N5.md`](../../viewer/verification/WP-N5.md).

## Out of scope

Networking and `persistd` (Phase 2). Rebase or close the stale PRs #27 (Ship Link) and #28 (Garage) before changing
those files.
