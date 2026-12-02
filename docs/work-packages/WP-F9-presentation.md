# WP-F9 — Presentation and input

Phase 1, wave 2 start, wave 3 finish (`docs/work-packages/WP-F0-phase1-plan.md`, row F9). F1 gave the registry, the
create command and its receipt contract; F4 pilot authority, `UC_DEMAND` and the actuation summary; F5 spinning body
frames and frame crossings; F6 `UC_QUANTUM` and the `UcQuantum` array; F10 the multi-environment scenario, its record
and its merged bundle. F9 joins them to the game:
- **the game's session loads the scenario bundle**, and there is one live session per game instance, bound to the
  registrar (§2);
- **placed ships get their identity by `Create` under a requested id**, with registrar resources keyed on the
  incarnation, so a re-created ship never inherits the grants or door state of the destroyed one (WP-N5's open item;
  the requirements of `WP-F1-entity-registry.md` §6) (§3);
- **flight and quantum input become commands** (`UC_DEMAND`, `UC_QUANTUM`, and the pad and door orders of F7) (§4);
- **publications drive the ship's transform, its thruster effects (WP-M4) and the HUD**, interpolated from the 60 Hz
  ticks to the render rate (§5, §7);
- **Unreal's world origin follows the player's frame**, across frames and bodies, and the scenario's environments and
  terrain are placed at their world frames (§6);
- **nothing flows back into simulation state** (`docs/04-persistent-universe.md` §3), and a test proves it (§8);
- the **measurements** F0 asks for (bridge cost, frame time against the N4 control) and **the owner's flight-feel
  assessment at 60 Hz**, whose outcome settles the 60 Hz row of the §4 register (§11, §12).

**Acceptance (F0, row F9).** "The trip flyable in PIE; game-thread bridge cost ≤ 1 ms p99; frame time recorded against
the N4 control; **flight feel at 60 Hz** assessed by the owner on the Golem and the Gladius (hover, slow docking, boost,
a hard turn), with the 60 Hz disposition updated in §4; ship identity: a real-pack Golem placed with an identity and
its seat claimed through the registrar, a failed placement, a denied destroy and its retry, a lost receipt (an
`APPLIED`, and a `DENIED` for a requested id already live), and re-creation while a seat and a door are held with
delayed old-incarnation operations (F1 brief §6)." §13 states how each item is measured and in which PR.

**Sources.**
- The briefs: WP-F0 (row F9, §3 of the persistent-universe document by reference, the seam's actuation summary, the
  waves), WP-F1 (§2 admission and execution, §3 receipts and recovery, §6 the requirements moved to F9), WP-F2 (§3 port
  assignment), WP-F3, WP-F4 (§1 the seam and capabilities, §3 pilot and demand, "the game sends a demand every frame
  with a short hold (§4 of F9)"), WP-F5 (§2.6 spinning frames, §2.5 crossings), WP-F6 (§4 orders and refusals, §8.1
  `UcQuantum`, §17 the presentation it leaves to F9), WP-F10 (§3 the record, §6 `level_from_authored`, §7 the terrain
  level, §9 "F9's"), WP-N1 (the session and tick hooks, the Scheduling gate's 1 ms), WP-N4 (the frozen-pose control),
  WP-N5 (the arbiter, keys and integrations), WP-M4 (thruster bindings).
- **In flight on other branches** (read with `git show`): WP-F8 on `wp/F8-capsule` (Part B: §15.2 the interfaces it
  reserves, §16 B1, B3, B4 and B5, which need F9); WP-F7 on `wp/F7-landing` (§3.1 content resource ids, §7 the Pad
  grant and `UC_PAD_SPAWN`, §8 hangar doors, §9 `UcLanding`, `UcPad`, `UcFrameAperture`, §12.5 the route witness, §14
  the contact gate's PIE half, §21 "a requirement on F9").
- The code at `0616667` (§1).

**Provenance in this brief.** As in F5–F8: **Sourced** when a value comes from data or from an adopted register row,
cited; **Declared** when F9 chose it, with the reason, a register row (§14) and its trigger and consequence (§15). F9
adds **no canonical rule**: every new value is presentation, input mapping, identity bookkeeping or a measurement
procedure. Nothing here is a Star Citizen game value; where a value sizes something the player sees or feels, it is
F9's own and the owner may change it (§17).

## Deliverables, in order

Each PR builds, has its own exit (§13), advertises only what it completes and needs no later PR's code.

1. **PR 1 — Session content and ship identity.** One live session per game instance, bound to the registrar, created
   from the scenario's recorded bundle (§2); bundles staged for packaged builds; the identity ledger: requested ids, one
   outstanding recoverable request per lane, receipt recovery, failed-placement cleanup and teardown (§3.1–§3.5);
   incarnation-keyed registrar resources, which change `ucsim` and `uc-rules/src/grants.rs` (§3.6, §9); the read-only
   content queries the game needs instead of decoding packs (§9.2); RPC routes for ad hoc ships. **Exit:** every
   identity item of F0's check, with real-pack Golems created by RPC at canonical poses (§13 PR 1).
   *Needs:* F1, F4, F6, F10 (merged). Scenarios without a bundle (every world-less scenario until WP-F8 PR 1 merges)
   keep the built-in content and local ships, as today.
2. **PR 2 — Placement, input and publication-driven presentation.** Scenario, Garage and ad hoc placements through
   `UC_PAD_SPAWN` under F7's pad grant, or `UC_CREATE` (§3.7); flight, quantum, landing-request and hangar-door input
   as commands (§4); ship actors posed from publications at render rate (§5.1–§5.3); thruster effects from the
   actuation summary (§5.4); the ship-driver extension point in the shared plugin; the presentation-independence test
   (§8). **Exit:** §13 PR 2. *Needs:* PR 1, WP-F7 PR 2 (`UC_PAD_SPAWN`, `UcPad`, pad resource ids).
3. **PR 3 — Origin following, environments at world frames, the HUD.** The presentation anchor and rebasing (§6.1–
   §6.3); every environment level and the terrain level placed at its world frame (§6.4); spinning frames presented
   (§6.5); the HUD (§7); content-frame doors presented; the `/sim` routes F7 Part B and F11 drive the in-game route with
   (§10.2). **Exit:** §13 PR 3. *Needs:* PR 2.
4. **PR 4 — Measurement and the flight-feel session.** The bridge-cost, presentation-cost, latency and frame-time
   measurements (§11); the Gladius scenario; the trip flown in PIE; the owner's flight-feel session and the 60 Hz
   disposition (§12); `viewer/verification/WP-F9.md`. **Exit:** F0's check (§13 PR 4). *Needs:* PR 3; for the whole trip,
   WP-F7 PR 2 (touchdown) and the owner's answer to WP-F6 §16 (the middle leg, F6 PR 3 or F7 §12.4).

Each PR updates the documents whose contract it changes (§16) and the register rows it brings in (§14).

**Numbering.** F9 adds no pack section, command, event, encoding, checkpoint or `RULES_VERSION`. It adds two library
capability bits, fixed now whatever the merge order (the coordinator's rule in WP-F7, "Capability bits are fixed"):
**`UC_CAP_INCARNATION` = 2,097,152** (2²¹) and **`UC_CAP_CONTENT` = 4,194,304** (2²²). 65,536 is `UC_CAP_FP_MODE`
(#105), 131,072 and 262,144 are WP-F8's, 524,288 is WP-F7's and 1,048,576 stays WP-F7's conditional second bit. The
new function slots are appended to `UcApi` (§9); no record of v3 grows.

## 1. What exists (from the code)

- **Two live sessions per game instance.** `UUCSimSubsystem` (`game/Source/UnrealCitizen/Private/Sim/UCSimSubsystem.cpp`,
  `Open`) creates an **unbound** live session on the toy content (`UCSim::ToyConfig(UC_LIVE)`), creates the toy bodies 1
  and 2 and ship 3 under requested ids, and runs the N1 Scheduling driver and the debug actor. `UUCGrantSubsystem`
  (`UCGrantSubsystem.cpp:152–168`) creates the process registrar and a **second**, registrar-bound live session on the
  same toy content for its actor (`1 + PIE instance`). Neither calls `uc_create_with_pack`. WP-F4's trusted pilot input
  (`UC_PILOT` from the registrar, `crates/ucsim/src/session.rs:45–78`) runs only in a bound session, so a ship flown by
  a seated pilot must live in the bound session.
- **The registrar keys flight control by ship id.** A pilot seat's claim grants `Resource::FlightControl(seat.ship)`
  (`crates/uc-rules/src/grants.rs:220–251`); the session reads `lease(FlightControl(id))` for each live ship and keeps
  a *pilot floor* per destroyed id so an old lease is not applied to a new incarnation (`session.rs:52–74`,
  `host.rs:67`). `UcSeatSpec` (`records.rs:606`) is `seat`, `ship`, `pilot`: no generation and no seat pose. A
  re-created ship therefore cannot be piloted while the destroyed one's flight-control lease is still held.
- **Game keys derive from the ship id alone.** `SCGrants::ShipId`, `SeatId`, `DoorId`, `LiftId` (`plugins/SCBridge/
  Source/SCBridge/Public/SCGrants.h:150–168`) hash `kind:key` strings with 64-bit FNV-1a; a ship's id is assigned once
  at placement (`ASCVehicle::GrantShipId`) through `SetPlacementShipId` / `StampPlacementShipId` /
  `StampLoadShipIdentity` (`SCViewerSubsystem.h:421–443`). Pads are keyed by environment request path and bay part
  (`PadId`), not by WP-F7's content resource id.
- **Recovery exists for the toy creates only.** `UCSim::RecoverCreate` and `UUCSimSubsystem::Recover` resolve a create
  whose receipt was lost from `uc_lane_receipt` and the baseline, with test injections (`InjectBusyLaneReceipts`,
  `InjectPartialSubmit`). The retention policy (`UCSimRequests.h`) never drops an unresolved request.
- **Display is the toy's.** `UCSimInterp.h` interpolates two bodies along X between publications keyed by
  `published_ns`, without extrapolation; `FUCSimView` carries frames and quantum rows but no ship poses.
  `FUCSimPublication` already reads frames, entities, receipts, events, tombstones, motions, actuations and quantum rows
  at v3.3 (`UCSimSession.h`).
- **Tick hooks.** `SCSimTickHooks.h`: `Latch` at `TG_PrePhysics` ahead of every vehicle and pawn, `Sample` at
  `TG_PostPhysics` before the camera manager. `UUCSimSubsystem` times both (`Bridge`, `LatchCost`, `SampleCost` series,
  `/sim/metrics`); N1 measured 0.032 ms p99 (`viewer/verification/WP-N1.md`). Input-to-display series exist for the
  driver (`ToAdmission`, `ToPublication`, `ToLatch`, `ToFrameEnd`).
- **Every ucsim call goes through `UCSim::Call`** (`Public/Sim/UCSimFpMode.h`), which holds
  `FScopedCanonicalFpMode` (MXCSR `0x1F80`) for the call.
- **Placement is Unreal's.** The scenario loads the vehicle with `LoadPreparedEntity(…, FleetShipId("you", vehicle))`
  (`UCScenarioSubsystem.cpp:248`); environments are presented with `PlaceOnFloor` (`SCEnvironment.cpp:196–237`); the
  Garage finds its bay occupant from Unreal bounds (`FSCEnvironment::OccupiedBounds`). One environment is loaded at a
  time (`USCViewerSubsystem::SetEnvironment`).
- **Thrusters.** `ASCVehicle::SetThrusterPreview` (`SCThrusterPreview.cpp:63`) drives each bound emitter's
  `User.SC.Strength` between its authored `Strength.X` (idle) and `Strength.Y` (full), switches to the authored
  afterburner effects in Boosted and leaves manoeuvring emitters (`bManeuvering`) at idle. Nothing ties it to motion.
- **The library is built with the reference model only** (`Host<M: FlightModel = Reference>`, `host.rs:56`): the game
  cannot run the substitute model.
- **Content in the game.** The game has no pack reader (the archive library is not in a packaged game) and no ABI call
  that describes content. The HUD's altitude, destination names and a placement's vehicle ordinal and pad id all live in
  the bundle.
- **On `main`, `phase1_route`'s pilot placement is a C2 in the large station hangar** (`game/Config/Scenarios/
  phase1_route.json`); WP-F8 PR 2 migrates it to the Golem on Green Glade's pad and moves the C2s to `phase1_clearance`.
  No scenario carries the Gladius. The prepared `phase1_route` bundle is 227 MB.
- **Input** is code tables (`SCFirstPersonCharacter.cpp:889–897`, `SSCViewportInput.cpp`); there is no flight input.

## 2. Session content: one bound session, loaded from the bundle (PR 1)

### 2.1 One session per game instance

- **The game instance owns one live session**, bound to the registrar, for its actor. `UUCSimSubsystem` owns the
  handle; `UUCGrantSubsystem` keeps the registrar token and its arbiter but submits and reads grants through that one
  session (`grant_submit`, `grant_read` take the session). The actor stays `1 + PIE instance`, stable across sessions;
  only one session per actor is ever open, so a replacement closes the old one first (N5a: held leases stay fenced
  until release or expiry).
- **At game-instance start** the session opens bound, on the built-in content, as the grant session does today. N1's
  toy debug content (bodies 1 and 2, ship 3, the Scheduling driver) is created only under `-UCSimToy` (and by the tests
  that need it); a bound session refuses the world's test-seat claims, so the toy seat cases run in their offline test
  sessions, unchanged.
- **At scenario start**, once `FUCPrepared::Problem(Shallow)` has passed and before any ship is placed, the session is
  replaced by one created from the record's bundle (§2.2). A scenario whose record has no bundle keeps the built-in
  session, and its ships stay local (`SCGrants::IsLocal`), as today.
- **Lifetime** is N1's: the session lives for the game instance (each PIE client owns one), `Close` stops and destroys
  it, a terminal error fails the grants closed (`FailSession`). `/sim/restart` re-opens on the current scenario's
  content.

### 2.2 Loading the bundle

- **Which file.** The record's `bundle.pack` (`Content/SCPacks/<id>/bundle.ucpack`), never a derived name (WP-F10 §3).
  The config copies the negotiated table's `toy_config` (rules identity and seed), sets `mode = UC_LIVE`,
  `pack_digest` to the record's `bundle.digest` (the BLAKE3 trailer), `registrar` and `actor`. `uc_create_with_pack`
  decodes the bundle, refuses a digest mismatch and a bundle that lacks a required section (`UC_INCOMPATIBLE`, WP-F1
  §1). The game refuses the scenario with the code; it never falls back to the toy content for a scenario that has a
  bundle.
- **Off the game thread.** The 227 MB read and `uc_create_with_pack` (decode, digest, admission) run on a background
  task, through `UCSim::Call` (the FP-mode contract holds on every thread). The handle is handed to the game thread when
  the task ends and used only there from then on. The scenario stays in `Loading` meanwhile.
- **The seed** is the table's `toy_config.seed` (Declared, §15): Phase 1's rules draw no random number on the route,
  and replay needs only that the seed is recorded; the session's open line logs the bundle digest, rules identity and
  seed.
- **Memory.** Each PIE client decodes its own copy. PR 1 records private bytes with one and with two PIE clients on
  `phase1_route` (reported, not gated).
- **Packaged builds** (WP-F10 §3: "a packaged build carries no pack until F9 adds their staging"): `game/Config/
  DefaultGame.ini` stages `Content/SCPacks` as non-UFS, and `game/scripts/package_showcase.ps1` copies the scenario's
  `bundle.ucpack` only (the per-environment and per-vehicle packs are prep inputs) and checks its digest against the
  record. The record-only startup check (`record_only_startup.ps1`) keeps the bundle in place and moves the other packs
  away. Packaging itself runs only on the owner's request.

### 2.3 Content the game needs (through §9.2's queries)

The game decodes no pack. At scenario start it asks the session once and keeps the answers for the scenario:
- each **vehicle**: its ordinal and section id (the bare class name); a placement's class resolves to its ordinal by
  that id, case-insensitively as WP-F10 compares classes, and must equal the record's `vehicles` index (a mismatch
  refuses the scenario);
- each **environment section**: its ordinal, id and the content frame that binds it (WP-F3 §6, WP-F8 PR 1 for
  world-less bundles);
- each **pad**: WP-F7's content resource id, its environment ordinal and its pose id, so a record placement's
  `"<mount>/<guid>"` resolves to the id its `UC_PAD_SPAWN` names;
- each **destination** (WP-F3, world schema 3): ordinal, frame, id and `on_parent_surface`, for the HUD and
  `UC_QT_TARGET`;
- each **body**: its frame, reference radius and atmosphere height, for the HUD's altitude (§7);
- each **Seat pose** of a vehicle: ordinal and full pose id, and, once WP-F8 PR 1's `interior` section is present,
  its seat row's pilot flag (§3.6).

## 3. Ship identity (PR 1; placements PR 2)

### 3.1 Requested ids

- **Fleet ships** (a scenario's placements and its primary vehicle, the Garage's) are created under their existing
  full-width identity, `SCGrants::FleetShipId(owner, entity)`, the same in every game instance (WP-N5).
- **Ad hoc ships** (`/ship/spawn`, `/sim/ship/create`, cargo scenarios' extra ships) get a fresh id the game draws: 64
  bits from the platform's cryptographic generator, never zero (Declared, §15). A create `DENIED` because the id is
  live or is a content resource id (WP-F7 §3.1) draws again, at most 4 draws in all, then the placement fails. Lane 0
  (minted ids) is never used for a ship the game must reconcile (WP-F1 §3).
- The id and its generation become the ship's **incarnation** `(id, generation)`, stamped on the actor
  (`ASCVehicle::GrantShipId` and a new `GrantShipGeneration`) only after the create's `APPLIED` receipt (§3.3). The old
  stamping paths (`SetPlacementShipId`, `StampPlacementShipId`, `StampLoadShipIdentity`) remain for the viewer and for
  scenarios without a bundle; in a bundle session the identity ledger (§3.2) is the only stamping path.

### 3.2 The identity ledger and the lane serializer

`FUCShipIdentity` (`game/Source/UnrealCitizen/Private/Sim/UCShipIdentity.*`, game thread) holds, per placement, its
state: `Requested → Applied → Stamped → Live → Leaving → Destroying → Gone`, or `Failed`, with the lane, request id,
target tick and the incarnation once known.

**Lanes are serialized across all of the game's producers** (WP-F1 §6: "each lane has at most one outstanding request
across all of the game's producers"). `FUCLaneQueue`, beside the session, is the only submission path in a bundle
session. Requests are of two classes:
- **recoverable**: `UC_CREATE`, `UC_PAD_SPAWN`, `UC_DESTROY`, `UC_REFRAME`, `UC_QUANTUM`, and from WP-F8 Part B
  `UC_DOOR_ORDER` and `UC_LIFT_CALL`. At most one is outstanding per lane, and **nothing else is submitted on that lane
  while it is outstanding**, so `uc_lane_receipt` always returns that request's receipt;
- **latched**: `UC_DEMAND`, and from WP-F8 `UC_WALK`. Each supersedes the previous one (WP-F4 §3: "the last applicable
  one wins by log order alone"); their receipts are counted, never recovered. A latched command due while a recoverable
  request is outstanding on its lane waits for its terminal; the demand's hold (§4.1) bridges the wait, and a wait
  longer than the hold lets the demand lapse to zero, which the HUD shows.
- Sequence and request ids increase per lane over the session (the existing per-actor counters become per-lane).
  `UC_BUSY` keeps the queue for the next frame in order; any other failure fails the queue's recoverable requests as
  `OutcomeUnknown` and drives their placements to cleanup.

### 3.3 Usable only after `APPLIED`

- A placement is **stamped** only after its `(lane, request_id)` is matched to an `APPLIED` receipt: from the
  publication, or, when it was lost, from `uc_lane_receipt`. A baseline must then show the returned incarnation
  `(id, generation)` live before the actor is stamped. **The baseline alone is never success**: a create denied because
  its requested id was already live leaves that id visible too.
- Until it is stamped, the actor is presentation of a pending placement: hidden (or a ghost at the requested pose, a
  debug option), with no seat, door, lift or flight resource registered.

### 3.4 Lost receipts

Receipts not read before a resync are not repeated (WP-F1 §3). For each outstanding recoverable request whose target
tick a baseline has passed:
1. read `uc_lane_receipt(lane)`; `UC_BUSY` asks again next frame;
2. the lane's receipt is this request's (same `request_id`): its code decides. `APPLIED` → check the baseline for the
   incarnation (§3.3) and stamp; `DENIED` / `STALE` → the placement failed (a `DENIED` create of a live id is the case
   F0 names);
3. the lane's receipt is a later request's: impossible under §3.2's rule; the game logs `UCSIM_LANE_ORDER` and treats
   the outcome as unknown (cleanup, §3.5);
4. no receipt (`UC_NO_DATA`) while the baseline is past the target tick: unknown (cleanup).

`UCSim::RecoverCreate`'s toy-only shortcut (generation one in a fresh session) is not used in a bundle session.

### 3.5 Failed placements and teardown

- **A failed placement** (the create refused, its outcome unknown, the Unreal level or actor failed, the seat catalog
  refused a row, §3.6) is cleaned up: if the incarnation exists (`APPLIED`, or unknown and visible in a baseline at a
  generation the game cannot exclude), the game destroys it, so **no create is left live and unknown to the game**. An
  unknown outcome whose id the baseline shows live is destroyed by its incarnation from the baseline only when the
  ledger's lane shows no other placement of that id; otherwise it is reported (`UCSIM_IDENTITY_ORPHAN`) and left to the
  owner of the id (the case cannot arise under §3.2).
- **Teardown** (store, despawn, scenario end, a failed placement after stamping), in order:
  1. flight input for the ship stops (no further demand; a latched one lapses within its hold);
  2. the ship's members leave: a seated pilot stands (the seat released through its cleanup handle, which releases
     flight control with it), and from WP-F8 PR 4 walkers aboard are moved out by the rules' own commands;
  3. its held door and lift grants are released, its claims in flight abandoned (N5b's handles);
  4. `UC_DESTROY` under the incarnation's fence;
  5. after the tombstone, the incarnation's registrar keys are retired (§3.6).
- **A denied destroy** (WP-F1 §1: "a ship whose frame still has members is denied") is retried when a later
  publication shows the ship's frame without members, never on a timer and never by force. A destroy `STALE` (the
  incarnation already gone) completes the teardown.
- **Scenario end and session close** run teardown for every live placement; what is still pending when the session
  closes is gone with it (a session's registry is the session's).

### 3.6 Incarnation-keyed registrar resources (`ucsim`, `uc-rules` grants; `UC_CAP_INCARNATION`)

The registrar has no generation, and today every seat, door and lift key derives from the ship id. F9 keys every
registrar resource of a ship on its incarnation:
- **The incarnation key.** `uc_rules::grants::incarnation_key(kind u32, ship u64, generation u32, index u32) → u64`:
  the first eight bytes, little-endian, of BLAKE3 `derive_key("UnrealCitizen incarnation resource v1")` over the four
  values little-endian. A zero key is refused wherever it is used (the placement fails). The game calls it through
  the new slot `incarnation_key` (§9.1), never re-implements it.
- **Seats.** The catalog row grows: `UcIncarnationSeat` (§9.1) carries `seat` (the key, `index` = the `Seat` pose
  ordinal), `ship`, `generation`, `pose` (the ordinal) and `pilot`. Rows are added by the new slot
  `registrar_incarnation_seats` when the incarnation is stamped. The registrar's `Seat` gains `generation` and `pose`.
  The same row again is accepted, a conflicting one refused (N5's rule), and a refusal fails the placement.
- **Flight control.** A pilot seat whose row has a non-zero generation grants
  `FlightControl(incarnation_key(UC_FLIGHT_CONTROL, ship, generation, 0))`; the session's trusted pilot input reads
  that key for each live ship's `(id, generation)`. Rows of generation zero (the arbitration corpus, N5's legacy
  `registrar_seats`) keep `FlightControl(ship)` and the pilot floor, so the arbitration corpus and its hashes are
  unchanged.
- **Doors and lifts** stay opaque keys the game derives (N5b), with the generation folded in: `SCGrants::DoorId` and
  `LiftId` hash `…:<ship>/<generation>/…`. Under WP-F8 PR 4 mapped doors and lifts leave the registrar for rules
  commands; unmapped ones keep these keys.
- **Pads** are keyed by WP-F7's content resource id (`Resource::Pad(id)`, `UC_PAD` = 3), replacing `PadId(environment,
  bay)` (WP-F7 §21's requirement on F9). The **Garage** keeps `FleetId(owner, entity)`: it names the fleet record, not
  an incarnation.
- **Retirement** (WP-F8 B4: "F9 reclaims destroyed incarnations'"). The new slot `registrar_retire(token, ship,
  generation, kinds, keys, count)` retires an incarnation: its catalog rows go at once (a later claim of its seat key is
  refused as not a seat); each listed lease row goes when it is unheld, now or at its release or expiry. A write or
  claim on a retired key is `UC_DENIED`. The game calls it after the destroy's tombstone (§3.5 step 5) with the
  incarnation's seat, flight-control, door and lift keys. `/grants/state` reports the retired and the pending-retirement
  counts.
- **What this guarantees.** A re-created ship (`generation + 1`) has new seat, flight-control, door and lift keys, so it
  inherits no lease, door value or lift state; a delayed operation of the old incarnation lands on a retired key
  (denied) or, in the session, carries the old generation (`STALE`, WP-F1 §2); a delayed old demand carries the old
  `(pilot, epoch)` and the new incarnation has no pilot (`STALE`, WP-F4 §3).
- **Across sessions** (two PIE clients) the same fleet ship at the same generation has the same keys, so N5's Authority
  races keep working on fleet ships; incarnations that differ between sessions do not share keys. Shared incarnations
  are WP-F8's Phase 2 follow-up "walking across sessions" (Declared, §15).

### 3.7 Placements (PR 2)

- **Scenario placements** (`placements` in the record, WP-F10 §3): each is spawned on its pad by `UC_PAD_SPAWN` (WP-F7
  §7.3) after the game holds the pad's grant: claim `UC_PAD` with the pad's resource id (§2.3), wait for the
  publication's `UcPad` row to show this actor at the granted epoch, then submit the spawn with `pad_epoch` = that
  epoch, `content` = the vehicle ordinal, the requested id (§3.1) on its lane, and `facing` 0 (Declared, §15: WP-F10's
  placements carry no facing). The lease is released once the spawn's receipt is in, unless the ship is to stay on the
  pad under grant (Garage, below). Refusals are WP-F7's codes 1–13, shown and logged by name.
- **The primary vehicle of a scenario without placements** (`c2_hangar`, `golem_showcase`): WP-F10's placements need a
  world, and WP-F8 §8 notes that nothing names the C2's pad. Declared rule (§15): the start environment's pads (from
  §2.3) that `UcPad` marks usable; exactly one → spawn there; none or several → the scenario is refused, naming the
  pads, unless the definition names one in the new optional `player.vehicle_pad` (a pad pose id; amends WP-F10 §2,
  checked shallowly and resolved at prep's deep check).
- **The Garage** (`USCGarageSubsystem`) keeps its checks, claims and commit (WP-N5), and places by `UC_PAD_SPAWN` on the
  bay's pad under the pad grant it already claims. **The bay occupant** is the pad's canonical occupant (`UcPad.occupant`
  and generation, WP-F7 §7.4), never Unreal bounds. Store is §3.5's teardown under the fleet fence.
- **Ad hoc ships** (`/ship/spawn`, `/sim/ship/create`) are `UC_CREATE` at a canonical pose the caller supplies (frame,
  millimetres, orientation): the RPC caller is an input source, like a player. WP-F7 refuses a create inside a pad
  volume (`IN_PAD_VOLUME`); the route says so.
- **Cargo scenarios' extra vehicles** become ad hoc creates at the poses their cargo definition gives, converted once
  from the definition into the environment's content frame (a definition value, not an Unreal transform); until a cargo
  scenario has a bundle they stay local.
- **The resting pose** is WP-F7's `landing::rest`, inside `UC_PAD_SPAWN`; the game never computes a ship pose.
- Every placement's identity follows §3.2–§3.5; a placement the rules refuse is a failed placement.

## 4. Input becomes commands (PR 2)

### 4.1 Flight demand (`UC_DEMAND`)

- **Who.** Only while the local player is seated in a pilot seat of a stamped incarnation and holds its flight-control
  grant (N5b: the seat grant carries the flight-control fence, `GetSeatGrant`), demands are sent with
  `pilot` = the session's actor and `flight_epoch` = the grant's epoch, header subject `(id, generation)`, frame and
  frame epoch zero (WP-F4 §3).
- **Cadence.** At the sample hook, **one demand per new target tick** (`NextTargetTick()` advanced since the last one;
  N1's driver rule): at most one per tick, every tick while piloting (a refresh even when unchanged), from the input
  state sampled in that frame (`sample_ns` = the frame's sample time). At frame rates below 60 Hz a frame covers several
  ticks and sends one demand.
- **Hold** `H` = **6 ticks** (100 ms; Declared, §15; the same as WP-F8's `UC_WALK`). A game thread that stalls longer
  than `H` lets the demand lapse to zero, and the reference model then brakes towards rest (WP-F4 §3, SCM target 0).
  N1's 100 and 250 ms stalls therefore show as short braking, which the HUD reports (§7) and the flight-feel session
  sees (§12).
- **Mapping.** Each linear axis and each angular axis of the input state is a signed fraction in `[−1, 1]` after the
  binding's dead zone and curve (owner question 1); the demand is `round(fraction × 10⁶)` ppm (WP-F4: ppm of the axis
  limit), so the mapping holds no ship value. **Modes:** SCM, boost (held), and precision (toggled). In precision mode
  the linear demand is in v-units: `round(fraction × P × 60,000)` with `P` = **1,000 mm/s** at full deflection
  (Declared, §15; the rules clamp to ±`scm_speed`). The maximum mode (`UC_MODE_MAXIMUM`) is bound only for tests.
- **Scripted intents.** `/sim/flight/intent` sets the input state for given target ticks (F8's "tick-stamped intents"),
  so the trip and the measurements are repeatable through the same command builder as a human.
- **What is never sent:** a demand derived from an Unreal pose, trace or physics value.

### 4.2 Quantum orders (`UC_QUANTUM`)

- Spool, Unspool, Target (a destination ordinal chosen in the HUD from §2.3's list), ClearTarget, Engage and Abort, each
  a recoverable request on the ship's lane (§3.2), with `pilot`, `flight_epoch` as for the demand.
- Their outcome is shown from the receipt: `APPLIED`, or a refusal by WP-F6 §4.4's code name (`result = (21 << 32) |
  code`); the drive's state comes from `UcQuantum`, never from the receipt alone. A lost receipt is recovered as §3.4
  and the HUD shows "outcome unknown" until then; the state row is authoritative either way.

### 4.3 Landing and hangar doors (WP-F7)

- **Landing request**: a binding claims the Pad grant of the pad the player selects in the HUD (the nearest usable pad
  of the current environment by default, from `UcPad` and §2.3), renews it while held (N5b), and releases it after
  touchdown or on cancel. Touchdown without the grant is WP-F7's (owner question 3 there).
- **Hangar door**: a binding sends `UC_ENV_DOOR` (WP-F7 §8) for the selected aperture (open or close), recoverable on the
  aperture's lane.

### 4.4 Bindings

Flight, quantum, landing and door bindings are a code table in the game module, like the first person's
(`SCFirstPersonCharacter.cpp:889`), active only while piloting; keyboard and mouse first, a gamepad and a HOTAS as the
owner decides (owner question 1). F9 never writes `*/Config/DefaultInput.ini`.

## 5. Presentation from publications (PR 2)

### 5.1 What is read

The latch reads every publication since the cursor (N1's loop) at the highest tier the game knows: v3.3 today, WP-F7's
and WP-F8's tiers when they merge (their `UcLanding`, `UcPad`, `UcFrameAperture`, `UcWalker`, `UcLiftState`,
`UcAperture` rows). For each **new tick** the presenter keeps a sample: the frames (translation and orientation), each
entity's exact motion (`UcMotion`: s-units, v-units, w-units), orientation, membership epoch and generation, and each
ship's actuation and quantum rows. The history holds **64 ticks** (Declared, §15; WP-F8 B3's link history), dropped
whole at a resync (a new baseline: no interpolation across the gap).

### 5.2 Time

- Ticks are placed on the **scheduler's timeline**: tick `k` at its deadline (`DeadlineOf(k)`, from `uc_schedule`'s
  origin), not at `published_ns`, so publication jitter does not reach motion. A debt reset starts a new timeline; the
  presenter snaps to it.
- The **display time** is the frame's sample time minus `D` = **one tick** (16,666,666 ns; Declared, §15). The bracketing
  ticks are interpolated; past the newest tick the presenter extrapolates by the newest exact velocity and angular
  velocity for at most `E` = **2 ticks**, then holds. `D` is a console variable (`uc.Present.DelayTicks`, 0–2) so the
  flight-feel session can compare variants (§12).

### 5.3 Poses

- **Between two ticks** of the same incarnation, both converted to the anchor frame (§6) with **their own tick's**
  frames: position linear (the integrator moves the exact position by the tick's velocity, WP-F4 §2, so the chord is the
  canonical path), orientation by shortest-arc slerp. Frame transforms in the chain are interpolated the same way, so a
  spinning body turns smoothly between publications (WP-F5 §2.6).
- **A frame change** between the two ticks (membership epoch differs) needs nothing special: each tick is converted
  with its own frames, so the presented pose is continuous across a canonical reframe.
- **A lifetime break** (generation differs, or the entity absent at one end) is never interpolated: the new incarnation
  is shown from its first sample.
- **Ship actors.** The ship's `ASCVehicle` is posed at the interpolated pose in the anchor frame, in Unreal's
  convention: pack millimetres ÷ 10 = centimetres on the same axes (the contact gate's mapping,
  `UCContactGateTests.cpp:496`, WP-F10 §6), orientation from the 2³⁰ quaternion. Ship components are movable; nothing in
  the ship's own logic moves the root while a driver owns it.
- **The ship-driver extension point** (`plugins/SCBridge/Source/SCBridge/Public/SCShipDriver.h`, new): `ISCShipDriver`
  claims a vehicle; while claimed, the viewer's placement paths (`PlaceOnFloor`, bay placement, Garage moves, Ship Link
  moves) do not move it, and `SCGrants` keys use the driver's incarnation. The plugin knows no session; the game
  registers the driver. The viewer registers none and behaves as before.
- **Entities without an actor** (bodies, ships of other placements not yet stamped) are drawn by the debug actor when
  `/sim/debug` is on.
- **Precision.** Every conversion is binary64 after an exact integer difference in the anchor frame (§6.2): a point
  within the rebase radius is presented within **0.1 mm** of an exact reference (a test tolerance, §13).

### 5.4 Thruster effects (WP-M4) from the actuation summary

F4 fixes the input: "F9's thruster effects and HUD read only [the actuation summary] and the published motion, never
model internals. Mapping an axis to the thruster ports that show it is presentation data, kept outside the model."
- **Per emitter**, at bind time, from the ship's authored data only: its **thrust direction** `d` (unit, ship frame),
  the negative of the plume direction of its effect's mount (the helper the exporter binds, with the effect's authored
  offset), and its **lever** `r`, the mount's position from the ship's pivot. (Declared, §15: the data gives no thrust
  vectors, F0 "Still open"; the plume's authored direction is the closest data. The centre of mass is unknown, N3 §4,
  so the pivot stands in.)
- **Per tick**, from `UcActuation.applied` (ppm, body frame): `a` = linear ÷ 10⁶, `α` = angular ÷ 10⁶;
  `s = clamp(max(0, d · a) + max(0, n̂ · α), 0, 1)` with `n̂ = (r × d) ÷ |r × d|` (zero when `|r × d|` is below 1 % of
  `|r|`). The emitter's `User.SC.Strength` = `Strength.X + s (Strength.Y − Strength.X)`; with `s` below 1 % of the range
  the emitter idles at `Strength.X` (WP-M4's Minimum).
- **Boost.** In `UC_MODE_BOOST` the main emitters with an authored afterburner effect (`bBoost`) use it while `s > 0`
  (WP-M4's Boosted), others keep their normal effect.
- Effects follow the interpolated actuation (linear between ticks). Ship Link's preview (WP-M4) stays a manual override
  for a parked ship and is disabled while a driver owns the ship.
- **Test** (§13 PR 2): on the C2 and the Golem, every main thruster's `d` is within 10° of the ship's +X (forward thrust,
  plume aft), every retro's within 10° of −X; a pure +X demand lights mains only, a pure yaw only emitters with a yaw
  lever of the demanded sign; a hold in gravity shows the compensating thrust (WP-F4: "during a hold the actuation
  summary reports the compensating thrust").

### 5.5 Landing gear and doors

Gear is always deployed in Phase 1 (WP-F7, gear retraction out of scope), presented deployed. Content-frame apertures
(hangar doors) are posed from `UcFrameAperture.open` through the game's door path (PR 3; WP-F7 §14 relies on it).
Ship doors and lifts keep N5b's registrar path until WP-F8 PR 4 maps them to `UcAperture` and `UcLiftState`.

## 6. Unreal's origin follows the player's frame (PR 3)

### 6.1 The anchor

- **The player** is the local walker once WP-F8 PR 4 creates one, otherwise the ship the player is seated in, otherwise
  the scenario's primary vehicle.
- **The anchor frame `A`** is the nearest **content frame** among the player's frame and its ancestors (ship frames
  skipped): the station exterior, a hangar, the city, Hurston's body frame, the route frame in transit (Declared rule,
  §15). It changes only when a **committed** frame change of the player (its membership epoch, WP-F1) moves that nearest
  content frame; interpolation never changes it.
- **Unreal's axes are `A`'s axes**, so an environment bound to `A` stands upright as authored, and a body-fixed site
  (Lorville's hangar under the spinning Hurston frame) is static in Unreal while the star turns.
- **The anchor offset `o`** is a point of `A` in exact s-units. Unreal's origin is at `o`: a canonical point `p` of a
  frame `X` is presented at `(T_{A←X}(p) − o) ÷ 36,000,000` cm (an s-unit is 1/3,600 µm; §5.3's axes).

### 6.2 Rebasing

- When the player's presented position is farther than **`R_rebase` = 10 km** from `o` (Declared, §15: single-precision
  centimetres keep 0.6 mm at 10 km, below the 1 mm lattice, for the parts of the engine that are not large-world aware:
  particle local spaces, audio, cloth), `o` moves to the player's position floored to whole metres in `A`.
- **On an anchor change** (`A` changes), `o` becomes the player's position in the new `A` floored to whole metres.
- Every conversion of a tick (§5.3) uses the current `(A, o)` for both ends, so a rebase between two frames moves
  nothing on screen; the camera, attached to the presented ship or walker, keeps its relative pose.
- **Exact first.** `T_{A←X}(p) − o` is formed in `i128` s-units for every `X` that is `A` or a descendant of `A` (the
  frames' translations are exact on the lattice); only that difference is converted to binary64. Frames outside `A`'s
  subtree compose in binary64 through their common ancestor (they are far and, beyond §6.4's visibility distance,
  hidden).

### 6.3 Moving the world

- **Translation-only changes** (a rebase, or an anchor change whose new axes equal the old ones within 10⁻⁹ rad)
  shift every loaded level and actor by the offset change with `ULevel::ApplyWorldOffset` (the engine's world-shift
  path, meant to move static components without making them movable; PR 3 first verifies on the fork that it does so
  for Nanite, Lumen and MegaLights content, and if not, falls back to the re-pose below and reports the cost), applied once
  in the frame the change takes effect, before the latch's presenter poses anything.
- **An anchor change that rotates the axes** (leaving the station exterior for L1, entering Hurston's frame) re-poses each
  loaded environment and terrain level with its new streaming transform: the level is made invisible, its transform set,
  and it is shown again (a re-registration). It is a hitch, measured and reported (§11); the route has a handful.
- Ships, walkers and the debug actor are posed every frame anyway (§5.3).
- **Nothing in canonical state changes with `(A, o)`**: they are presentation, never sent (§8).

### 6.4 Environments and terrain at their world frames

- **Every environment** of the record is streamed at scenario start (WP-F10 §9: "loading several environments at once …
  F9"). Its level is shown at its world frame: the level's streaming transform is
  `U_A(T_{A←F}) · level_from_authored⁻¹`, where `F` is the content frame that binds the environment (§2.3), `U_A` the
  anchor conversion of §6.1, and `level_from_authored` the record's translation (WP-F10 §6: "F9 places an environment at
  its world frame through the inverse of this transform"). The pack point `p_mm` then appears exactly where the rules have
  it.
- **The terrain level** (WP-F10 §7) is placed at its recorded `frame`'s pose the same way, with the glb's own transform
  (the mesh is already composed into the frame).
- **Visibility.** A level is visible while the nearest point of its bounds lies within **`D_vis` = 200 km** of the
  player (Declared, §15; WP-F10 §7 notes `f32` keeps 1.6 cm within ±200 km). Hidden levels stay loaded; a scenario with
  levels too large to keep loaded is a later streaming package.
- **A single-environment run** (WP-F7 §14's `-Pad` selector, `scripts/contact_gate.ps1 -Environment`) loads only the
  selected environment, still at its world frame.
- **The gate's mapping.** `UCPresent::ToWorld(frame, s-units)` and `ToCanonical(world cm)` (the latter for comparison and
  automation only, never into a command) replace the contact gate's `actor transform × (p_mm ÷ 10)`, so the gate keeps
  working under origin following. WP-F10's gateway witness ("F9's direction") is re-run through it.

### 6.5 Spinning frames and the sky

- A spinning body frame's orientation is interpolated per §5.3; when the anchor is inside the body, the body and its
  sites are static in Unreal and the star moves.
- **The sun.** An environment level's directional light, when it has one, is oriented from the star frame's origin to
  the anchor (Declared, §15); its intensity and colour stay authored.
- Hurston beyond the terrain patch, atmospheric scattering and the star's disc are out of scope (decision 6: the coarse
  mesh plus the hangar).

## 7. The HUD (PR 3)

Our own design (the owner's rule: HUDs, MFDs and cargo UI are replaced by our designs), in the game module
(`Private/UI/Flight/`), a hand-written `USTRUCT` view model refreshed **once per publication** (§3 of the persistent-
universe document), drawn with `SCHudPaint`/`SCHudStyle`. It reads only publications, §2.3's content answers and the
local input state:
- **Flight:** speed in the parent frame (`|v|`, m/s), the mode, the pilot and flight-control state (held, epoch), the
  six demanded and applied bars (`UcActuation`), "demand lapsed" when the latest applied demand has expired (§4.1).
- **Environment:** the current frame's name (content frame id), altitude above the nearest body ancestor (presented
  distance from the body frame's origin minus its reference radius, binary64, presentation only; within 1 mm of the
  rules' radius, WP-F5 F5-2), inside the atmosphere when the altitude is below the body's atmosphere height.
- **Quantum** (`UcQuantum`): state, spool, target name, calibration (ppm → %), the flags as words (aligned, in the
  warning band, obstructed), in transit the travelled and total distance and the time to the predicted arrival tick,
  cooldown; the last order's outcome by WP-F6 code name (§4.2).
- **Landing** (WP-F7, PR 3 if merged): the selected pad, its holder and epoch (`UcPad`), the request's state, `UcLanding`
  (landed, cleared, gears in contact), the hangar doors' state.
- Layout and content are subject to the owner's review (owner question 4). Gravity and density are not shown: the
  rules' values are not published and the HUD does not recompute them.

## 8. Nothing flows back into simulation state

**The rule** (`docs/04-persistent-universe.md` §2, §3): "no gameplay mutation outside a core command; … never across the
boundary: … Unreal mutating sim state, Chaos answering a canonical query, … global coordinates". F9's commands carry
only:
- input fractions and modes from devices or scripted intents (§4);
- canonical ids, generations, epochs and fences from publications and registrar receipts;
- content values from the record and §2.3's queries (vehicle ordinals, pad ids, destination ordinals, `facing` 0);
- for ad hoc creates, the caller's canonical pose (§3.7).

They never carry an Unreal transform, a trace, a physics result, the anchor `(A, o)` or an interpolated value.

**Enforced by structure.** Commands are built in one place (`Private/Flight/UCCommandBuilder.cpp`) whose inputs are the
types above; `FUCLaneQueue` (§3.2) accepts only its output. A unit test lists the builder's input types.

**Tested by independence** (PR 2, extended in PR 3): the same scripted intent log (`/sim/flight/intent`, tick-stamped,
and the scripted pad and seat requests with tick-addressed due ticks, WP-F8 r5-19's transport) run four times — at 60
fps, at 30 fps, with every presented actor's collision and the presenter's interpolation disabled, and with `D` = 0
and 2 — gives the **same admitted command log and the same state hash at every tick**. Divergence names the tick and
the first differing command.

## 9. ABI additions (`ucsim`, PR 1)

No v3 record grows and nothing canonical changes: no encoding, checkpoint, rules or corpus change. Slots are appended
to `UcApi` (WP-F1 §3: "the API table itself grows only by appending slots"); each new record carries its size and
version, is asserted in Rust (`offset_of`) and in C (`static_assert`), and is staged with the generated header.

### 9.1 Incarnation keys and the catalog (`UC_CAP_INCARNATION` = 2,097,152)

| Slot | Contract |
| --- | --- |
| `incarnation_key(kind u32, ship u64, generation u32, index u32, out *u64) → u32` | §3.6's derivation; pure; `UC_INVALID` for a zero ship, a zero generation or an unknown kind; checks the FP mode like every entry but `uc_get_api` |
| `registrar_incarnation_seats(token u64, rows *const UcIncarnationSeat, count u32) → u32` | adds rows atomically (all or none): each `seat` must equal `incarnation_key(UC_SEAT, ship, generation, pose)`, `generation ≥ 1`, `pilot` 0 or 1; the same row again accepted, a conflicting one (another ship, generation, pose or pilot for a key) `UC_INVALID`; at most 256 rows per call |
| `registrar_retire(token u64, ship u64, generation u32, kinds *const u32, keys *const u64, count u32) → u32` | §3.6's retirement; keys of the incarnation's catalog rows are found by the registrar itself; listed lease rows retire when unheld; idempotent |

`UcIncarnationSeat` (40 bytes): `size u32` (0), `version u32` (4), `seat u64` (8), `ship u64` (16), `generation u32`
(24), `pose u32` (28), `pilot u32` (32), reserved `u32` (36, zero). The registrar's arbitration corpus is unchanged
(legacy rows); new corpus files `arbitration-incarnation*.json` cover two incarnations of one ship racing for their pilot
seats, a delayed old-incarnation claim and write after retirement, and retirement of a held seat at its release.

### 9.2 Content queries (`UC_CAP_CONTENT` = 4,194,304)

The content is immutable for a session, so the answers are copies with no tick:

| Slot | Contract |
| --- | --- |
| `content_count(session, kind u32, out *u32) → u32` | the number of items of a kind |
| `content_item(session, kind u32, index u32, out *UcContentItem) → u32` | one item by ordinal; `UC_INVALID` out of range |

`UcContentItem` (184 bytes): `size`, `version`, `kind u32` (vehicle 1, environment 2, pad 3, destination 4, body 5,
seat 6), `index u32`, `frame u32` (the binding or owning frame; 0 when none), `owner u32` (a pad's environment ordinal, a
seat's vehicle ordinal), `resource u64` (a pad's content resource id; 0 otherwise), `value_mm [2] i64` (a body's
reference radius and atmosphere height in mm, floor; zero otherwise), `flags u32` (a destination's `on_parent_surface`,
a seat's pilot flag when the `interior` section gives one, bit 31 "flag known"), `id_len u32`, `id [128] u8` (the
section, pose or destination id, UTF-8; an id longer than 128 bytes is refused when the session is created, WP-F10's ids
are far shorter). Every field is copied or exactly derived from the bundle (`uc_rules::Content`); the radius rounding is
WP-F5 F5-2's.

### 9.3 Not added

- No environment-sample or capability array: the HUD shows no gravity or density (§7), and under the reference model
  every ship hovers (WP-F0 seam). The later model's brief adds WP-F4's per-ship capability publication when the game
  needs it.
- No caller-visible change to `uc_read`'s tiers: F9 reads whatever tier the game's buffers select.

## 10. Interface contracts

### 10.1 What WP-F8 Part B gets from F9

| WP-F8 needs | F9 provides | Where |
| --- | --- | --- |
| The game's session loading the scenario bundle (PR 4) | §2: one bound session per game instance from the record's bundle, with the `actor` and `interior` sections once WP-F8 PR 1 writes them | PR 1 |
| Placed ships' identity by `Create` under a requested id (PR 4) | §3: `FUCShipIdentity::Incarnation(placement)` and `PrimaryIncarnation()` (the scenario's primary vehicle, which WP-F8 §8 resolves `player_start` against), an `OnStamped(placement, id, generation)` delegate and `OnGone` | PR 1, PR 2 |
| Incarnation-keyed seat and flight-control resources, each seat's `Seat` pose ordinal and pilot flag in F9's catalog (PR 3's registrar integration) | §3.6 and §9.1: `incarnation_key`, `UcIncarnationSeat` rows `(seat, ship, generation, pose, pilot)`; the pilot flag from the `interior` seat row when present, else from the game's seat record matched by the seat's port path to the `Seat` pose id (Declared bridge, §15, retired when WP-F8 PR 1 merges). WP-F8's test catalog (`registrar_test_catalog.rs`) is replaced by this shape | PR 1 |
| Reclamation of destroyed incarnations' leases (B4) | §3.6 retirement, called at teardown; `/grants/state` counts back at baseline after each re-creation | PR 1 |
| One outstanding request per lane for door orders and lift calls (WP-F8 §7.3, B5) | `FUCLaneQueue` (§3.2): `UC_DOOR_ORDER` and `UC_LIFT_CALL` recoverable on the ship's lane, `UC_WALK` latched on the walker's | PR 1 (the queue), WP-F8 PR 4 (its kinds) |
| Walker presentation in the same space as ships (B5's driver) | `UCPresent`: the anchor, `ToWorld`, and `PoseAt(entity, display time)` with §5's interpolation, lifetime breaks and frame conversion over the 64-tick history; WP-F8's `ISCWalkerDriver` poses the first person with it. The anchor follows the walker (§6.1) | PR 2, PR 3 |
| The latch handing every tick's publication to consumers (stale-epoch counting, the observer) | `UUCSimSubsystem::OnTick(const FUCSimTick&)`: every new tick in order, before the presenter; `OnResync` | PR 2 |
| The observer in the game's session (B3, B5) | the frame-link history (64 ticks of `UcFrame` rows) and the session's timeline (§5.2) for its display clock; the sample stream and ring are WP-F8's | PR 2 |
| Presentation independence with identical commands (B5, r5-19) | §8's harness, which WP-F8 PR 4 extends with walker intents | PR 2 |
| The driver's game-thread cost ≤ 1 ms p99 (B5) | §11's bridge series with a per-producer breakdown (`flight`, `walker`, `identity`, `grants`, `present`) | PR 4 |
| Real-pack replay logs (r5-20) | the session's admitted command log and every tick's state hash recorded by `/sim/record` (bundle digest, rules identity, seed, admission order and tick); system commands (`UC_PILOT`, `UC_PAD_LEASE`) are recorded from their command events and ticks, and their replay path is WP-F7 B-2's test-only `ucsim` path | PR 4 |

F9 does not present walkers itself, run the observer, define `UC_SEATING`, or change door and lift presentation
under the driver; those stay WP-F8's.

### 10.2 What WP-F7 Part B (and F11) get from F9

| WP-F7 needs | F9 provides | Where |
| --- | --- | --- |
| Pad grants keyed by the content resource id (§3.1, §21) | §3.6; `SCGrants::PadId` replaced | PR 1 |
| Pad placements by `UC_PAD_SPAWN` under the grant, with the requested id (§7.3, §21) | §3.7 | PR 2 |
| Apertures posed open "through the game's door path" for `e/approach/…` and the attached-pad witness (§14) | §5.5: content-frame apertures presented from `UcFrameAperture`, and `/sim/env_door` to order one | PR 3 |
| The PIE half of the gate under origin following | §6.4: `UCPresent::ToWorld` / `ToCanonical`, single-environment loading for `-Pad` and `-Environment` | PR 3 |
| The in-game route (F11's RPC driver; F7's route steps in the game) | `/sim` routes: `ship/create`, `ship/destroy`, `ships` (identity ledger), `pad/claim`, `pad/release`, `pad/spawn`, `env_door`, `flight/intent` (tick-stamped), `quantum` (orders), `content` (§9.2), `present` (anchor, rebase count, levels), `record` (§10.1); each returns receipts and the relevant rows (`UcPad`, `UcLanding`, `UcFrameAperture`, `UcQuantum`) as JSON with ids as decimal strings (WP-F1 §6). The driver replays WP-F7 §12.5's steps (its brain's demands as intents) and compares the game's receipts and hashes with `uc-bot`'s | PR 3 |
| The landing HUD, gear and door animation (§24 "Presentation … F9") | §7, §5.5 | PR 3 |

### 10.3 What F9 needs from others

- **WP-F7 PR 2**: `UC_PAD_SPAWN`, `UC_PAD_LEASE`'s behaviour, `UcPad`, `UcLanding`, `UcFrameAperture`, `UC_ENV_DOOR`, the
  pad resource ids (PR 2 of F9 waits for it).
- **WP-F8 PR 1**: bundles for world-less scenarios and the `interior` seat rows; **PR 2**: `phase1_route` migrated to the
  Golem pilot on Green Glade's pad (the trip needs it). Until then, F9's tests use RPC-created Golems (§13 PR 1).
- **The owner's answer to WP-F6 §16** for the middle leg of the PIE trip.

## 11. Measurement (PR 4)

### 11.1 Bridge cost ≤ 1 ms p99 (F0)

- **What counts:** every game-thread microsecond F9's session layer spends in the two hooks and in its submissions:
  reads and their decode, receipts and recovery, the identity ledger, `FUCLaneQueue` and its submits, the command
  builder, the presenter's history and pose math, the HUD view-model refresh — N1's `Bridge` series extended, with a
  per-producer breakdown (§10.1).
- **Reported beside it, not in it:** the engine's own transform propagation when the presenter moves actors
  (`present_move`, timed around the `SetActorTransform` calls, as WP-N4's "root move"), the thruster `User.SC.Strength`
  updates, and the world shifts and level re-poses of §6.3 (`rebase`, with each hitch's duration).
- **Where:** `phase1_route` in a standalone Development game (`Start-SCViewer -Game`), 1440p, the scripted trip segment
  of §12.2 (departure, a boost run, hard turns, a quantum leg, the Lorville approach), at least 10 minutes; also in PIE
  for information. p99 over every frame (N1's nearest-rank percentile). **Gate:** bridge ≤ 1 ms p99.

### 11.2 Frame time against the N4 control (F0: recorded)

The WP-N4 method (`viewer/verification/WP-N4.md`): each moving run between two **controls frozen at the same flight's
poses** (A B A), outward views included. `/sim/present freeze` holds the presenter at a recorded pose sequence and jumps
between them as N4's frozen controls did; the session keeps running. Reported: wall, game-thread, render-thread and GPU
p99 for the Green Glade departure (outward, space) and the Lorville approach over the terrain level; the Δ against the
controls, beside N4's +20.1–22.1 % (terrain) and +7.7 % (space). Recorded, not gated; a result worse than N4's is
investigated before PR 4 merges.

### 11.3 Latency

Input sample → admission → the tick that applied it → its publication → the latch → the end of the first frame that
shows it (N1's `ToAdmission`, `ToPublication`, `ToLatch`, `ToFrameEnd` for demands), plus `D`: p50 and p99, per
variant of §12. Reported, and given to the owner with the session.

## 12. The flight-feel session at 60 Hz (PR 4; owner)

F0 §4 makes the 60 Hz tick's adoption conditional on it: "60 Hz tick: the flight-feel check its adoption is conditional
on". The register row reads "**adopt** … flight feel checked in Phase 1".

### 12.1 Setup

- **Ships:** the Golem (`phase1_route`, the migrated record) and the Gladius (a new scenario `feel_gladius`, prepared by
  normal prep: the Gladius on a usable pad of the Lorville XL top hangar, chosen by its landing-area GUID in the
  definition; and, for the Golem in gravity, `feel_golem` the same with the Golem). Where the session runs is owner
  question 2.
- **Manoeuvres** (F0): **hover** in Hurston's gravity above the Lorville pad and over the terrain mesh; **slow docking**
  in precision mode onto a pad from 20 m, creeping the last metres at a few mm/s to 1 m/s; **boost** (a straight run
  and a boosted turn); **a hard turn** (full pitch and yaw demand, SCM and boost), in vacuum at Green Glade and in
  Hurston's atmosphere.
- **Variants**, switched by the operator and not named to the owner while flying: `D` = 1 tick (default), `D` = 2,
  `D` = 0 with extrapolation; and a **diagnostic** presentation decimated to 30 Hz (every second tick shown), which tells
  a tick-rate effect from others: if 30 Hz and 60 Hz feel alike, the tick rate is not what is felt.
- **Recorded** per run: the session's command log and hashes (`/sim/record`), §11's series and latency, the owner's
  verdict per manoeuvre and variant (acceptable or not, and what was felt), and screen captures if the owner wants them.

### 12.2 The scripted baseline

Before the owner's session, the same manoeuvres run scripted (`/sim/flight/intent`) on both ships, so the session's
numbers have a repeatable baseline and the PIE trip (§13 PR 4) is shown to work end to end.

### 12.3 How the outcome updates the register (`docs/04-persistent-universe.md` §4) and F0

| Outcome | Register row "60 Hz tick" | F0 |
| --- | --- | --- |
| Acceptable at the default | **adopt**, "flight feel confirmed by the owner on the Golem and the Gladius at 60 Hz (WP-F9, date)" | row F9's register column: confirmed |
| Acceptable only with a presentation variant (`D`, extrapolation) | **adopt**, the variant becomes F9's default (a register row change of §14) | confirmed, with the variant |
| Not acceptable, and the cause is the reference model's response (the same in every variant and at 30 Hz) | **adopt** unchanged; the finding goes to the D21 own-model harness (WP-F0 "Later") | noted under D21 |
| Not acceptable, and the cause is the tick rate (60 Hz distinguishable from 30 Hz and still felt with every variant) | **open**: an owner decision between a higher tick rate (re-registers the motion lattice, which is exact under integer acceleration at 60 Hz: a new `RULES_VERSION` and corpus) and non-canonical local prediction of the own ship reconciled to publications (a new presentation package) | the 60 Hz condition stays open until decided |

The owner decides the classification; F9 supplies the evidence (§12.1). The verification record holds the session.

## 13. Tests and exit checks

Build: `cargo test --locked` on the changed crates with no warnings; the editor build of `UnrealCitizenEditor`;
`scripts/check_determinism.ps1` equal on both targets (unchanged rules, new arbitration corpus files);
`UnrealCitizen.Sim`, `UnrealCitizen.Grants`, the grant PIE tests, the scenario tests and the contact gate green.

### PR 1 — session content and identity

- **`ucsim`:** layout asserts for `UcIncarnationSeat` and `UcContentItem`; `incarnation_key` golden values written from
  this brief (not from the implementation) and equal on both targets; the catalog's atomicity, conflict and 256-row
  limit; retirement (unheld now, held at release, held at expiry; a claim and a write on a retired key `UC_DENIED`);
  trusted pilot input for two incarnations of one id (the new one piloted at once while the old lease is still held);
  legacy rows unchanged (the existing arbitration corpus byte-identical); content queries against `uc_rules::Content` for
  every kind on the `phase1_route` bundle (ignored, archive) and a synthetic bundle; the FP-mode check on every new
  slot.
- **Game automation** (`UnrealCitizen.Sim.Identity.*`, on the `phase1_route` bundle, Golems created by `/sim/ship/create`
  in Green Glade's exterior frame at test poses outside every pad volume):
  - **placed with an identity**: `APPLIED`, stamped `(id, 1)`, its pilot seat claimed through the registrar on the
    incarnation key, `UC_PILOT` applied in the session (the publication's pilot is the actor);
  - **a failed placement**: the actor's level load forced to fail after `APPLIED` → destroyed, tombstoned, keys retired,
    nothing live and unknown; and a create refused (a requested id equal to a content resource id) → no actor;
  - **a denied destroy and its retry**: a body reframed into the ship's frame → `UC_DESTROY` `DENIED`; the body leaves →
    the retry `APPLIED` without a timer;
  - **a lost receipt**: publications skipped across the receipt's tick (a test hook that skips the latch's reads for
    more than `UC_HISTORY_CAPACITY` ticks, so the next read is `UC_RESYNC`) for an `APPLIED` create (recovered from `uc_lane_receipt`, stamped after the
    baseline check) and for a create `DENIED` because its requested id is live (recovered as denied, **not** taken as
    success although the id is visible);
  - **re-creation while a seat and a door are held**: the pilot seat and a door write held on `(X, 1)`; teardown
    releases them; `(X, 2)` created; delayed operations of the old incarnation injected after the re-creation — a seat
    claim on the old key (denied, retired), a door write on the old key (denied), a demand with the old pilot epoch
    (`STALE`), a destroy naming generation 1 (`STALE`), a quantum order with the old epoch (`STALE`) — and `(X, 2)`'s
    seat, door (at its authored rest, epoch 0) and pilot unaffected; with the old seat's lease left to expire instead,
    the same outcome;
  - lanes: a recoverable request outstanding while demands are due (demands wait, the hold bridges), and a partial
    submit (`InjectPartialSubmit`) keeping order;
  - the session swap at scenario start with the grant subsystem's held leases (none held at start; the swap closes
    first) and a terminal session error failing grants closed (N5b).
- **Bundle:** a wrong digest, a missing file and a bundle without a required section each refuse the scenario by code;
  the load runs off the game thread (the game thread's longest frame during it reported); private bytes with one and two
  PIE clients reported.

### PR 2 — placement, input, presentation

- **Placement:** the migrated `phase1_route` Golem spawned by `UC_PAD_SPAWN` on Green Glade's pad under its grant
  (claim → `UcPad` holder and epoch → spawn → `APPLIED` → stamped → lease released), its `UcLanding` landed and cleared;
  a spawn with a stale `pad_epoch` (`NOT_HELD`, code 5) failing the placement; `c2_hangar`'s C2 by the world-less rule
  (one usable pad) once WP-F8 PR 1 gives it a bundle; a definition naming `player.vehicle_pad`; two usable pads without it
  refused by name; the Garage retrieving onto the bay pad and storing (teardown), its occupant from `UcPad`.
- **Input:** a scripted intent log through the command builder: demands one per target tick with hold 6, the pilot's
  epoch, refused when not seated or without the grant; precision mode at 1 mm/s (60,000 v-units) reaching the rules
  exactly; boost; a 250 ms game-thread stall (N1's `/sim/stall`) lapsing the demand, braking shown by the actuation;
  every quantum order and its refusal names (`UC_QT_ENGAGE` before calibration: WP-F6's code); a landing request and a
  hangar door order.
- **Presentation:** the presenter against an exact reference (a Rust-computed pose list for a recorded publication
  stream, `i128` and 256-bit) within 0.1 mm and 10⁻⁶ rad at every display time for: straight flight, a hard turn, a
  frame crossing into Hurston's grid, a spinning frame, a resync, a lifetime break (destroy and re-create at another
  pose: no interpolated point between); extrapolation stops after 2 ticks.
- **Thrusters:** §5.4's test on the C2 and the Golem.
- **The seam's exit with the substitute model** (WP-F4 §1: "F5, F7 and F9 repeat their exits with the substitute
  model"): the game library runs the reference model only, so a recorded publication stream from an offline `ucsim`
  session under `Substitute` (a test helper writes the records) is fed to the presenter, the thruster mapping and the HUD
  view model through the same functions; their outputs depend only on the published motion and actuation (a model-tag
  change alone changes nothing).
- **Independence:** §8's four runs equal.

### PR 3 — origin following, environments, HUD

- **Anchor:** the Golem's trip segment (pad → L1 → quantum → Hurston's frame → Lorville's hangar, by intents and the
  route's orders): the anchor changes exactly at the committed frame changes, never otherwise; rebases every 10 km; no
  presented jump (the camera's world-space path continuous within 1 mm across every rebase and anchor change after
  removing the offset); each hitch's duration reported.
- **Environments:** every pad of every environment presented within 2 cm and 0.1° of `ToWorld` of its canonical pose
  (WP-F10's fixed-pad tolerances) with the anchor at the station, at L1 and at Lorville; WP-F10's gateway witness
  through the inverse transform; the terrain level's centre vertex at its recorded frame within 2 cm.
- **The contact gate** (`scripts/contact_gate.ps1`) with zero disagreements on `c2_hangar` and on `phase1_route
  -Environment 0`, through `ToWorld`, with the anchor deliberately offset by 100 km (so a missing conversion shows).
- **HUD:** view-model unit tests from recorded rows (every quantum flag word, every refusal name, a lapsed demand, the
  altitude against the rules' F5-2 radius within 1 mm).
- **Routes:** each `/sim` route of §10.2 with a high-bit id round-tripped.

### PR 4 — F0's check

- **The trip flyable in PIE:** `phase1_route` from the prepared start: pad grant, spawn, seat, lift-off, departure,
  quantum to Hurston, the middle leg per the owner's WP-F6 §16 answer, Lorville's pad grant, hangar door, touchdown
  (`UC_LANDED`, cleared), by the scripted pilot through intents; flown again by the owner in the session if the owner
  wants. The run's receipts and every state hash recorded.
- **Bridge ≤ 1 ms p99**, frame time against the N4 control, latency (§11).
- **The flight-feel session** on the Golem and the Gladius, its verdicts and the 60 Hz disposition (§12), written to
  `viewer/verification/WP-F9.md`, the register row and F0 updated.
- **Identity** (PR 1's items) re-run on the real `UC_PAD_SPAWN` path: the Golem on Green Glade's pad re-created while its
  seat and a door are held.

## 14. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
| --- | --- | --- |
| Incarnation-keyed registrar resources | seats, flight control, doors and lifts keyed on `(ship, generation)`: `incarnation_key` (BLAKE3 `derive_key("UnrealCitizen incarnation resource v1")`, first 8 bytes LE, zero refused) for seats and flight control, generation folded into the game's FNV keys for doors and lifts; legacy generation-0 rows keep `FlightControl(ship)` and the pilot floor; retirement after the tombstone | **Declared** (WP-F9 §3.6; the requirement is WP-F1 §6's) |
| Pad grant key | WP-F7's content resource id, replacing `PadId(environment, bay)` | **adopt** (WP-F7 §3.1) |
| Ad hoc ship ids | 64 random bits from the platform CSPRNG, non-zero, at most 4 draws on `DENIED` | **Declared** (WP-F9 §3.1) |
| Placement facing | 0 (the ship's +X along the pad's +X) for every placement | **Declared** (WP-F9 §3.7) |
| Session seed | the table's `toy_config.seed` for bundle sessions | **Declared** (WP-F9 §2.2) |
| Demand cadence and hold | one `UC_DEMAND` per target tick while piloting; hold 6 ticks (100 ms) | **Declared** (WP-F9 §4.1; WP-F4 §3 "a short hold") |
| Precision full scale | 1,000 mm/s (60,000,000 v-units) at full deflection | **Declared**, owner-tunable (WP-F9 §4.1) |
| Display delay and extrapolation | ticks placed at the scheduler's deadlines; display at the frame's sample time minus 1 tick; extrapolation at most 2 ticks, then hold | **Declared**, settled by the flight-feel session (WP-F9 §5.2, §12) |
| Presentation history | 64 ticks of frames, motions, actuations and quantum rows | **Declared** (WP-F9 §5.1; WP-F8 B3's link history) |
| Anchor rule | the player's nearest content frame (ship frames skipped), changed only on committed frame changes; Unreal axes = the anchor's | **Declared** (WP-F9 §6.1) |
| Rebase radius | 10 km; the new offset the player's position floored to whole metres | **Declared** (WP-F9 §6.2) |
| Level visibility | 200 km from the level's bounds | **Declared** (WP-F9 §6.4; WP-F10 §7's precision note) |
| Thruster mapping | per emitter, direction from its mount's plume and lever from the pivot; strength from the applied actuation as §5.4 | **Declared** (WP-F9 §5.4; F0's open "physical thrust axes") |
| Bridge cost | ≤ 1 ms p99 on the game thread over §11.1's scripted run, standalone Development | **adopt** (Phase 0 Scheduling gate, WP-N1); F9 re-measures with flight |
| 60 Hz tick (re-registered by PR 4) | the flight-feel outcome of §12.3 | **adopt** confirmed, or **open** for the owner (§12.3) |

F9 copies no Orrery code or constant. F9 adds **no rounding row**: the only rounded value it publishes is a body's
radius in a content answer, which is WP-F5's row F5-2; the incarnation key is exact. Presentation conversions are
binary64 after exact integer differences (§6.2) and are not canonical.

## 15. What stays Declared

| Item | § | Trigger | Consequence | Test |
| --- | --- | --- | --- | --- |
| Seed = `toy_config.seed` | 2.2 | a rule that draws randomness on the route | every session of a build draws the same stream | the open line logs it; replay uses it |
| Ad hoc ids random, 4 draws | 3.1 | a fourth collision with a live or resource id (astronomically unlikely) | the placement fails with a message | a forced-collision test |
| Facing 0 | 3.7 | a pad whose approach needs the other facing | the ship stands reversed on that pad | the spawn test |
| World-less primary vehicle: the single usable pad, else `player.vehicle_pad` | 3.7 | an environment with several usable pads and no definition field | the scenario is refused by name | §13 PR 2 |
| Same fleet ship, same generation → same keys across sessions | 3.6 | two PIE clients with differing incarnation histories | their copies stop sharing seats; Phase 2's shared incarnations fix it | an N5 Authority rerun on fleet ships |
| Pilot flag from the game's seat record until WP-F8 PR 1 | 10.1 | a seat whose port path matches no `Seat` pose | the seat gets no catalog row (unusable) and is reported | the catalog test |
| Hold 6 ticks | 4.1 | a game-thread stall over 100 ms, or a recoverable request outstanding longer | the ship brakes towards rest for the rest of the stall | the 250 ms stall test |
| Precision full scale 1 m/s | 4.1 | the owner's docking preference | finer or coarser docking control | the 1 mm/s test |
| `D` = 1 tick, `E` = 2 | 5.2 | the flight-feel session | 16.7 ms added latency against extrapolation's mispredictions | §12 |
| Linear position between ticks | 5.3 | always | the canonical chord exactly; velocity steps at tick edges are visible as such | the reference test |
| Anchor = nearest content frame | 6.1 | an anchor change with rotated axes | a level re-pose hitch | measured, §11.1 |
| Rebase 10 km, whole metres | 6.2 | always | sub-millimetre precision for engine parts that are not large-world aware | §13 PR 3 |
| Visibility 200 km | 6.4 | a site visible from farther away | it pops in at 200 km | — |
| The sun from the star frame | 6.5 | an environment whose authored light is not a sun | that light is turned anyway | the Lorville and Green Glade check |
| Thruster direction from the plume, lever from the pivot | 5.4 | an emitter whose plume is not along its thrust; an off-pivot centre of mass | the wrong emitter lights for a manoeuvre | §5.4's test |

## 16. Contracts this package amends, per PR

| PR | Document | Change |
| --- | --- | --- |
| 1 | `WP-F0-phase1-plan.md` row F9 | scope adds `crates/ucsim` (registrar, the new slots) and `uc-rules/src/grants.rs` (seat generation and pose, the flight-control key), and `game/Source/UnrealCitizen/Private/Sim/` (one session, the ledger) beside `Private/Flight/`; F9 needs F7 PR 2 for its PR 2 and F8 PR 1–2 for world-less bundles and the migrated route |
| 1 | `docs/04-persistent-universe.md` §3 | one bound session per game instance; `UC_CAP_INCARNATION`, `UC_CAP_CONTENT`, their slots and records; §4 rows of §14 |
| 1 | `WP-N5-fenced-grants.md` "Persistent keys" | keys on the incarnation; the pad key is WP-F7's resource id; ad hoc ships are no longer local in a bundle session; retirement |
| 1 | `WP-F1-entity-registry.md` §6 | "Moved to F9" marked done by F9's PR 1 and PR 2 |
| 1 | `WP-F10-scenario.md` §3, §4 | the bundle staged for packaged builds; the record-only startup keeps the bundle |
| 2 | `WP-F10-scenario.md` §2 | optional `player.vehicle_pad` |
| 2 | `WP-M4-thruster-vfx.md` | thrusters driven from the actuation summary while a driver owns the ship; the preview a parked-ship override |
| 3 | `WP-F10-scenario.md` §6, `scripts/contact_gate.ps1` | the gate maps through `UCPresent::ToWorld`; the gateway witness through it |
| 4 | `docs/04-persistent-universe.md` §4, `WP-F0-phase1-plan.md` | the 60 Hz row's disposition (§12.3) |

## 17. Owner questions

1. **Input bindings and devices.** Keyboard and mouse first: is the mouse a virtual joystick (offset from centre → rate)
   or relative (delta → rate)? Which keys for strafe, vertical, roll, boost, precision, quantum, landing request and hangar
   door, and is a gamepad or a HOTAS wanted in Phase 1? *Recommendation:* mouse as virtual joystick for pitch and yaw,
   WASD strafe and throttle, Space/Ctrl vertical, Q/E roll, Shift boost, a toggle for precision, B for the quantum panel,
   N for landing request; gamepad later. Dead zones and curves are tuned in the session.
2. **The flight-feel session.** When, and where: Lorville (gravity and atmosphere: hover, docking onto the hangar pad,
   hard turns over the terrain mesh) and Green Glade (vacuum: boost and hard turns), cockpit camera or a chase camera too?
   *Recommendation:* both places, cockpit first, the variants of §12.1 unnamed to the owner, the Golem then the Gladius.
3. **Latency over smoothness.** If the session finds the default's 16.7 ms of display delay felt, may the default
   become extrapolation (`D` = 0) with its occasional corrections? *Recommendation:* decide from the session (§12.3 row 2).
4. **The HUD.** Our own design (the owner's rule). Content as §7 and a minimal layout for Phase 1? *Recommendation:* yes;
   the owner reviews it in the session.

No other decision is needed: §15's items are presentation and identity choices the data cannot make, and none changes
a rules outcome.

## 18. Out of scope

- Quantum travel effects and the `VFX*` / `ShaderNode*` velocities of the quantum section (WP-F6 §17), Mach cones,
  vapour trails (WP-F5's aero FX fields), camera effects, sound for flight (WP-A1 later).
- Hurston as a planet beyond the terrain patch, atmosphere rendering, the star's disc.
- Walking presentation, the observer and the sample stream (WP-F8 Part B); door and lift presentation under the walker
  driver (WP-F8 PR 4).
- Other actors' ships and avatars (Phase 2), remote interpolation, interest management.
- Non-canonical local prediction of the own ship (only if §12.3's last row is chosen).
- Streaming environments in and out by distance (all of the record's levels stay loaded).
- Gear retraction and animation state (WP-F7 §24), the Garage's elevators.
- Packaging (on the owner's request only).

## Design review

| Round | Reviewer | Findings | Outcome |
| --- | --- | --- | --- |
| — | not yet reviewed | — | — |
