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

Revised after Codex Terra's two reviews of PR #84 (`out/review/n5b-terra.md` and `out/review/n5b-terra-r2.md`, both "do
not merge") and Codex Astra's third and fourth (`out/review/n5b-astra-r3.md`, `out/review/n5b-astra-r4.md`, both "merge
after fixes"). Each finding is answered in `viewer/verification/WP-N5.md`, under "Review fixes" and rounds two to four.

### Extension point (shared plugin)

`plugins/SCBridge/Source/SCBridge/Public/SCGrants.h` declares `ISCArbiter`:

| Call | Contract |
| --- | --- |
| `Claim` | Held once granted and renewed by the arbiter; `OnLost` runs once if the lease is lost anyway. |
| `Release` | Releases with the held fence. Without a cached grant the registrar decides from one successful view (holder, fence and the actor's pose read together), bound to the occupancy the release was asked for (the last claim this actor was granted for the key): a resource it shows this actor holding under that fence is released under it; one not held, or held under a later claim's fence, is answered not granted, never a success for "nothing held". A busy registrar defers the release to the next latch, still bound to that occupancy, so it can never release a later hold of the same key; the release returns a handle that `Abandon` accepts while it is deferred and after it is submitted (a seat's walking baseline retires it). The outcome carries the authoritative pose (`bSeated`, `PoseEpoch`), also for a release refused because the lease had already gone. |
| `Use` | Sets a held resource's value under its fence (a lift's published state). |
| `Write` / `WriteAt` | One atomic fenced write of an unheld resource's value (`UC_SET`): at the epoch observed now, or conditional on an expected epoch (an epoch read with the value, a granted write's terminal epoch). Any write after that epoch makes it denied. |
| `Holds` / `Verify` | `Holds` is the cached state. `Verify` reads the registrar now, for commit points. |
| `IsPending`, `Read`, `RegisterSeats` | A request not yet decided; the resource's state with the reading actor's pose, from one read; seat mappings as a ship is placed. |
| `Abandon`, `Releaser` | Forget a request in flight (its callback never runs; a claim it grants is released at once). The releaser is a cleanup handle that releases or abandons a key through the arbiter that granted it, whatever object asked for it is gone by then. It reports the release's outcome; the arbiter keeps the fence until the terminal. |

An outcome is `bGranted` only when it is granted and still current when it is read:
- **Claims.** The requester holds the resource under the terminal fence, not expired. Otherwise the outcome is
  `bSuperseded` (an expired grant another actor took) and is never held.
- **Writes.** No later write has won. Otherwise the outcome is `bSuperseded`, and the current value is in the outcome.
- **No decision.** `bUnknown` when no decision will come (the session closed, or grants are unavailable). A request
  rejected before admission (`AdmissionCode`) or refused by this instance (`bRefusedLocally`) was not decided either:
  `IsDecided()` is false for all three, and nothing else in the outcome (holder, pose) is then the registrar's word. A
  door order and a lift input are told so, and a seat claim counts as a refusal, never as a denial.
  An answer of a failing session is one of these (`bUnknown`), also when the registrar had decided: no motion, no
  follow-up order, no seat taken.

`SCGrants::For(world context)` returns:
- the application's arbiter for that world;
- in a game with shared grants configured whose session did not open, the **denying arbiter**: every request is
  refused inside the call with `bUnknown` (fail closed);
- otherwise (the viewer, commandlets, `-UCNoGrants`) the **immediate arbiter**, which grants inside the call. The viewer
  behaves as before N5b, in the same frame.

`SCGrants::For(ship)` is the arbiter of a ship's seats, doors and lifts: its world's, except for a **local** ship
(`SCGrants::IsLocal`, below), which always gets the immediate arbiter.

The plugin knows no registrar and no game code.

### Persistent keys

`SCGrants::Id` is 64-bit FNV-1a of `kind:key` (lower-case UTF-8, never zero). A ship's id is assigned **once, at
placement**, and kept for the actor's lifetime (`ASCVehicle::GrantShipId`). Seat, door and lift keys derive from it.

| Resource | Key |
| --- | --- |
| Ship (`ShipId`) | The id its placer gave the placement. The loaded ship's identity goes with its accepted load request (`LoadGarageVehicle`, `LoadPreparedEntity`: `StampLoadShipIdentity`). An instance's identity is given once the instance has been requested (`SetPlacementShipId`, `StampPlacementShipId`). Either is given to the actor when the actor is assigned, and dropped if that load fails or is cancelled, so a later ordinary load is local. The Garage and a scenario give a fleet ship `FleetShipId(owner, entity)`, the same in every game instance. An environment uses its request path. A ship without a placer (spawned ad hoc, a local tool) has no persistent identity: it is **local**, its id (entity and actor name) names it in its own instance only, and its resources never reach a shared arbiter, so two instances with different spawn histories cannot meet on its keys. Later spawns, removals and owner changes do not change an assigned id. |
| Seat | Ship id and the seat's port path |
| Door | Ship id, the door rig's port path (else its owner entity), fragment and joint; where several rigs share those (instances of one door entity without a port), also the rig's order among them in the ship's doors |
| Lift | Ship id, the lift's interior and entity id |
| Pad | Environment request path and the ship elevator part's name (`FSCEnvironment::FindShipBay`) |
| Garage (fleet ship) | Ship Link player and entity |

Door values encode the granted state: `1 + open + 2 × locked`. Zero means never written. A lift's value is its
holder's published state (`SCGrants::LiftValue`, `FSCLiftIntent`): 6 bits each for the stop it is at, its current
target and up to five queued stops (each `stop + 1`, 0 for none), a bit for its doors at that stop (open or opening),
then a 15-bit revision that is never zero.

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
- **Terminal session errors.** `UC_PANIC`, `UC_POISONED`, `UC_STOPPED`, `UC_INCOMPATIBLE` and `UC_UNSUPPORTED`, from
  any read or submit, are handled once, centrally (`FailSession`).
  - A decision already read in that latch is delivered once, without authority: `bUnknown`, with the receipt of what the
    registrar decided. Nobody moves a door, takes a seat or starts a follow-up on it.
  - The session closes, and every queued, in-flight or deferred caller is answered once with `bUnknown`. An ordinary
    close does the same.
  - The instance fails closed (the denying arbiter), and then every held grant's loss handler runs (a seated pilot
    stands up).
  - Nothing is retried forever; `UC_BUSY` (and `UC_NO_DATA`, `UC_RESYNC`) is retried. A request made after that is
    answered at once.
- **Releases are never retried by the arbiter** under the registrar's current fence: that fence can belong to a later
  claim of the same actor. A renewal answers only for the lease it was sent for (its fence).
- **Abandoned requests.** One never sent is never sent. One sent whose acknowledgement is pending goes on, and an
  abandoned claim it grants is released at once.
- **Lost leases.** Values still queued under a lost fence (a lift's published state) are dropped, never sent.
- **Watch.** At 10 Hz it reads the doors and lifts of the world's shared ships. A door's epoch is acknowledged only
  once the door shows its value; a lift's state goes to `ASCVehicle::ReconcileLift` (below). Local ships are skipped.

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
  - **Exit.** The seat is released through the cleanup handle with its fence after the exit clip (phase `Release`).
    Walking resumes on a confirmed release, or on a refused one whose authoritative pose is already walking (the lease
    had expired). A refused release while still seated keeps the seated view and goes again (every 0.5 s) through the
    arbiter, which releases under the registrar's fence while the actor holds the seat; at worst the lease runs out,
    and expiry is a walking baseline. A release still undecided after 2 s (a stalled queue or session) is reconciled
    against the registrar every 0.5 s, and one rejected before admission or refused by this instance at once (else it goes
    again): one successful read showing the seat not this actor's and the actor walking is a walking baseline
    (`SEAT_RELEASE_BASELINE`). The old release is then retired (abandoned: never sent if still queued, its callback
    never run if decided late), so it cannot act on a later claim of the seat.
  - **Stop while seated (`Stop`).** A vehicle or kit change, a new exploration, or an entry or exit that cannot go on,
    with the vehicle and the character alive, waits the same way (phase `Leave`): the character stays seated until the
    release is confirmed or the registrar shows it walking. `Stop` again while waiting (a second exploration) changes
    nothing: only `Teardown` ends the wait.
  - **Teardown (`Teardown`).** Only when the character or its vehicle is going, or no decision will come (`bUnknown`),
    does the character stand up at once; the cleanup handle releases.
  - **Lost lease.** The character stands up (`SEAT_LEASE_LOST`): expiry installed walking.
  - **Pilot.** The driver-role grant carries the flight-control fence (`GetSeatGrant`).
  - **Taken seat.** A seat held by another actor shows *Seat occupied*.
- **Walking samples.** The local first person's frame-local X in mm goes at 20 Hz (`uc.Grants.PoseEveryTicks`) on
  its pose epoch. A sample still queued under an older epoch is dropped. One in flight is denied.
- **Doors (`ASCVehicle::OrderShipDoor`, `FencedDoorPlay`).** Orders and plays are queued per door, in order.
  - **Resolution.** At the head of the queue a shared order is resolved from one successfully decoded registrar snapshot
    (`ReadDoorSnapshot`: both bits and the epoch from one read). No-op success is decided from the snapshot, never
    from the local door. Otherwise the target takes the order's bit and the other bit from the snapshot (an open keeps
    the registrar's lock, a lock keeps its open), written in one atomic `WriteAt` conditional on the snapshot's epoch.
  - **Never written.** A door the registrar has no value for is at its authored rest (`bStartsOpen` from the asset,
    unlocked) at epoch 0, and always takes its first write (no no-op success).
  - **Lock orders** check access when granted before the lock changes; refused, nothing changes and the registrar is
    corrected back to the prior lock under the write's fence.
  - **The owner's cargo open** of a locked door is written as one two-bit transition (open and unlocked); its relock is
    a later lock order (`RestoreCargoDoorLocks`).
  - **Order ids.** Every order has a stable id; its outcome and its correction's complete that order only.
  - **Unavailable.** A snapshot that cannot be read or decoded refuses the door's queued orders ("Grant service
    unavailable"): no write at a guessed epoch, no success.
  - **Presentation and access.** The snapshot is presented on the door, as presentation only. Access checks (role,
    cargo, an occupied doorway, a pending secure) are this instance's; the lock they read is the snapshot's
    (`DoorOrderRefusalAt`).
  - **Orders** are not refused before the read: their refusal is checked at the head of the queue and again when
    granted (with the granted lock). Seat gateways always order in a shared game, whatever the local door shows.
    A decision made before an order (a secure, a lock toggle, a linked door, a cargo request) reads the registrar's lock too
    (`RegistrarDoorLock`), never the one that is drawn.
  - **A close after an own open** (a sensor's, a seat gateway's, a cargo relock's) is fenced on that open's epoch in every
    shared session: a door somebody opened again since stays open, and a relock ends there. A sensor and a relock follow
    only an open that they wrote; a seat closes a gateway that it found open too, at the epoch it was found at.
  - **Outcomes.** Whoever goes on from an order takes its outcome. Nobody waits for the result of a press or a sensor's
    close (the door shows it), nor of what is asked again from the state (a lift's door, a relock's close, a transfer's way
    into a hold: refused after the request returned, its door is ordered again and the reason is not told).
  - **A satisfied lock order** still cancels a pending secure (an unlock accepted while a secure close plays), as on
    `main`.
  - **Plays** are cargo and environment-access opens and closes, cargo relocks, doors an interaction delivers, and
    `sc.Doors.Play` in a shared game. They play when granted.
  - **Contention.** A write denied or superseded by another actor's does not move the door. The order is resolved again
    against the newest value: satisfied by it, it succeeds; otherwise it answers "Door in use" (or "Door order
    superseded").
  - **Correction.** A write granted but not taken as written is corrected (the order's bit as the door took it, the
    other as written) with a `WriteAt`
    conditional on that write's terminal epoch. A later actor's write makes it denied, and the door presents that
    value. The order behind waits for the correction.
  - **Covered:** first-person E, panels, door sensors and their timed close, seat gateways, Ship Link UI and RPC,
    secure-ship (the close, then the lock), cargo access opens (`SCEnvironmentAccess`), cargo closes and relocks
    (`RestoreCargoDoorLocks`), interaction deliveries, and the debug batch.
  - **Presentation (state-driven).** At 10 Hz the arbiter reads every written door of the world's shared vehicles and
    presents the registrar's value whenever the door shows anything else (another actor's write, a pose reset, a
    refused presentation, a presentation-only event), except while this client's own order for the door is pending.
- **Lifts (`ASCVehicle::LiftInput`).** A press that reaches a lift, and the `sc.Lift.Call`, `Request` and `Doors`
  console orders, act under the lift's grant.
  - **Holding.** While the instance holds the grant an input acts at once. Otherwise it is queued and the lift is
    claimed.
  - **Under the grant.** The carriage's moves and doors are consequences under the grant. The holder publishes every
    change of its state (a stop queued, a leg chosen, an arrival, its doors opening or closing at a stop) with `Use`
    (`PublishHeldLifts`), its final state before it releases the lift once idle.
  - **The operator only.** A lift's own consequences (`Host.Emit`: its arrival closing the hatch, a gateway reopened)
    are shared door writes only where this instance operates the lift, read from the registrar now under the lift's
    fence (`OperatesLift`, `LiftAuthorityNow`, never the cached hold). Elsewhere they are local presentation, and the
    door watch then shows the registrar's value. They are never presses: they claim nothing.
  - **Lift consequences** carry their lift and its fence. They are checked again when written and when granted;
    without the lift they are dropped or put back. They join only orders with the same lift and fence.
  - **Denied, superseded or lost.** Local control ends (`EndLiftControl`): queued inputs are dropped, the lift's door
    writes not yet sent are dropped (one in flight abandoned before it goes), its queued values are dropped by the
    arbiter, and the lift is reconciled with the registrar's state at the next watch. A leg still moving finishes as
    presentation.
  - **Session ended** (WP-F9; an arbiter with sessions). The stops a shared lift still has to serve, its own and a
    follower's, are cancelled with the session they were ordered in; a leg under way arrives.
  - **Teardown.** The handle kept with each lift grant releases a held lift, or abandons a claim in flight, when the
    vehicle ends play (stored, unloaded): no lease outlives its vehicle.
  - **Lift-driven doors** (the gate and landing doors) move with the lift only: `sc.Doors.Play` refuses them in a shared
    game.
  - **Following (`ReconcileLift`).** For a lift another actor operates, a new revision's target and queued stops are
    requested locally and the local queued stops it does not hold are cancelled. The revision is acknowledged only once
    applied (tried again otherwise), and never while this instance holds or claims the lift. At every watch (whatever
    the revision), a follower at rest at the published stop presents the published door state.
  - **Queue.** A lift queues at most five stops (`FSCLift::MaxQueuedStops`, what its published state carries); another
    is refused (`LIFT_QUEUE_FULL`).
  - **Settled** (`/wait lift_idle`, `IsLiftSettled`): idle, no lift grant held or claimed, and no request of the arbiter
    on the lift undecided (a release in flight).
  - **Recovery.** A follower idle away from the authoritative final stop (a blocked leg, a missed revision, a holder
    gone mid-trip) is sent there again, at most every 2 s. The registrar keeps the last state after a release or an
    expiry.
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
held check, is lost (`OnLost`). The held check reads the registrar every 30 frames and at least every 0.25 s, so a low
frame rate cannot outlast the renewal margin. A game instance that stops renewing (closed, or stalled past 5 s) loses its leases
at expiry, as N5a specifies. A grant read after it expired is superseded and never acted on.

### Deferred, with the reason

- **Linked leaves** (`item_port_links`). They move under the source door's grant. Remote instances reproduce them
  when they apply the source door's state.
- **Lift consequences already admitted** (round four, 5): a lift-generated door write already admitted commits against the door's epoch alone, and its callback can be abandoned on lift loss before it checks the lift fence.
- **Retry backoff for a persistently obstructed follower.** A follower whose leg stays blocked is sent to the final
  stop again every 2 s, without growing backoff. It writes nothing shared, so this is noise, not divergence.
- **The Garage floor retrieval's placement search** (pre-existing on `main`; see `viewer/verification/WP-N5.md`). The
  search stops at its 60,000-candidate cap in `c2_hangar`.
- **A toggle delivered by an interaction** picks its direction from the door as shown. Its write is resolved against
  the registrar.
- **A lift's idle power-down.** It is an event only (the carriage and its doors do not move) and runs on each instance
  from its own clock, under no grant.
- **A persistent identity for ad hoc ships** (`/ship/spawn`, `/ship/despawn`, cargo scenarios). There are no shared
  ship entities in Phase 0. Such a ship is local (its resources use the immediate arbiter) until an authoritative
  creation gives it an identity. Scenario ownership is not seeded as held; the first store claims it.
- **Cargo transactions** (box and cell reservations). Future work; their door writes are fenced as ordinary door
  writes.
- **Flight input under the flight-control fence.** There is no player flight integrator (Phase 1).
- **Presenting other actors' avatars and ships.** There is no entity replication in Phase 0. Agreement is on the
  grant state, the doors, the lifts and the UI (seat prompt, Garage row).

### Amendments from WP-F9 PR 1

- **The registrar belongs to the process** (§2.1): created once on first need (`UCSim::ProcessRegistrar`), destroyed only
  at module shutdown; request ids per actor live as long as it does. No game instance destroys it.
- **One session per game instance** (§2.2): the instance's `UUCSimSubsystem` session, bound to the registrar for its
  actor; `UUCGrantSubsystem` submits and reads grants through it and opens none of its own. `-UCNoGrants`: one unbound
  session, every grant the immediate arbiter's. A grant session failure (N5b's `FailSession`) closes the one session.
  Before a session closes (a restart, a bundle's start or end, the end of the game instance) the arbiter releases what its actor
  holds through it and waits for the registrar's decision (at most 0.5 s): the seat is free at once. The leases of a session
  that failed run out, as N5a specifies.
- **Strict attachments** (§4.3): opened only by `uc_create_strict_with_pack` (a scenario's bundle; a bound
  `uc_create_with_pack` stays legacy). A strict actor may not use `UC_SEAT`, `UC_LIFT` or `UC_POSE` (`UC_INVALID` at
  admission); its ship resources are `UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10, `UC_SHIP_LIFT` 11 under handles
  `uc_registrar_register` allocates per incarnation (ids `(h << 24) | index`, only the exact registered rows). The strict
  attach first releases the actor's own legacy seats and lifts. `uc_registrar_retire` and detach release and remove
  everything under a handle; an exact retry keeps its original admission and terminal, a fresh request on a retired
  handle is denied, each view with the actor's current pose. `uc_stop` and `uc_destroy` return `UC_POISONED` for a poisoned registrar.
- **No presentation write-back** for strict attachments (§5): the door correction write is legacy only (a strict door
  that does not take its target reports `DOOR_PRESENTATION_FAILED` and re-presents the registrar's value), toggles take
  their target from the registrar snapshot, lift playback consequences are presentation only, `PublishHeldLifts` and
  `ReleaseIdleLifts` are legacy only, the environment-access lock bit is the snapshot's, the pose producer is off.
- **Per-resource arbiter** (`SCGrants::For(Ship, Kind)`): in a bundle world an environment's lift is local and its door
  shared; Unreal-placed ships are local (§3.7, until F9 PR 2); pads and Garage records shared.
- **The admission audit** (§5): the arbiter keeps a set of request ids filled on the first `UC_ACCEPTED` return (before
  acknowledgement handling); its size equals the registrar's first-admission count (`uc_admitted_counts`).
- **Gates:** the two-client scenario gate runs on `c2_hangar` with `-UCSessionMode=Legacy`; the PIE teardown gates
  assert zero registrar users, zero sessions and joined workers with the registrar token still live.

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
