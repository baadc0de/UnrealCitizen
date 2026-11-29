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

## Verification

- **Authority gate:** two PIE clients race for one seat, one pad and one Garage retrieval: exactly one winning grant per
  contested resource; every request gets its admission receipt and exactly one terminal outcome (granted or denied);
  a dropped acknowledgement and a retried request return the same outcome without a second grant; an old-epoch command after a handoff
  has no effect; the two clients' UI and an observer agree; the arbitration corpus gives the same receipts on Linux.
- Existing seat, door and Garage automation still pass in single player.

## Out of scope

Networking and `persistd` (Phase 2). Rebase or close the stale PRs #27 (Ship Link) and #28 (Garage) before changing
those files.
