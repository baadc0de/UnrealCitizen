# WP-F9 — Presentation and input

Phase 1, wave 2 start, wave 3 finish (`docs/work-packages/WP-F0-phase1-plan.md`, row F9). F1 gave the registry, the
create command and its receipt contract; F4 pilot authority, `UC_DEMAND` and the actuation summary; F5 spinning body
frames and frame crossings; F6 `UC_QUANTUM` and the `UcQuantum` array; F10 the multi-environment scenario, its record
and its merged bundle. F9 joins them to the game:
- **the game's session loads the scenario bundle**, and there is one live session per game instance, bound to the
  registrar (§2);
- **placed ships get their identity by `Create` under a requested id**, with registrar resources owned by the
  session's incarnation of the ship, so a re-created ship never inherits the grants or door state of the destroyed one
  (WP-N5's open item; the requirements of `WP-F1-entity-registry.md` §6) (§3);
- **flight and quantum input become commands** (`UC_DEMAND`, `UC_QUANTUM`, and the pad and door orders of F7) (§4);
- **publications drive the ship's transform, its thruster effects (WP-M4) and the HUD**, interpolated from the 60 Hz
  ticks to the render rate (§5, §7);
- **Unreal's world origin follows the player's frame**, across frames and bodies, and the scenario's environments and
  terrain are placed at their world frames (§6);
- **nothing flows back into simulation state** (`docs/04-persistent-universe.md` §3), enforced at one submission path
  with typed provenance and tested with a negative control (§8);
- the **measurements** F0 asks for (bridge cost, frame time against the N4 control) and **the owner's flight-feel
  assessment at 60 Hz**, recorded with the register's 60 Hz row (§11, §12).

**Acceptance (F0, row F9).** "The trip flyable in PIE; game-thread bridge cost ≤ 1 ms p99; frame time recorded against
the N4 control; **flight feel at 60 Hz** assessed by the owner on the Golem and the Gladius (hover, slow docking, boost,
a hard turn), with the 60 Hz disposition updated in §4; ship identity: a real-pack Golem placed with an identity and
its seat claimed through the registrar, a failed placement, a denied destroy and its retry, a lost receipt (an
`APPLIED`, and a `DENIED` for a requested id already live), and re-creation while a seat and a door are held with
delayed old-incarnation operations (F1 brief §6)." §13 states how each item is measured and in which PR.

**Sources.**
- The briefs: WP-F0 (row F9, the seam's actuation summary, the waves), WP-F1 (§1 registry operations, §2 admission and
  execution, §3 receipts and recovery, §6 the requirements moved to F9), WP-F2 (§3 port assignment), WP-F3 (§6 content
  frames and the reframe error), WP-F4 (§1 the seam and capabilities, §2 rounding rows 5 and 9, §3 pilot and demand:
  "the game sends a demand every frame with a short hold (§4 of F9)"), WP-F5 (§2.4 the body-link reframe error, §2.5
  crossings, §2.6 spinning frames), WP-F6 (§4 orders and refusals, §8.1 `UcQuantum`, §17 the presentation it leaves to
  F9), WP-F10 (§3 the record, §6 `level_from_authored`, §7 the terrain level, §9 "F9's"), WP-N1 (the session and tick
  hooks, the Scheduling gate's 1 ms), WP-N4 (the frozen-pose control), WP-N5 (the arbiter, keys and integrations),
  WP-M4 (thruster bindings).
- **In flight on other branches** (read with `git show`): WP-F8 on `wp/F8-capsule` (Part B: §15.2 the interfaces it
  reserves, §16 B1, B3, B4 and B5, which need F9; §18 the Phase 2 follow-up "walking across sessions"); WP-F7 on
  `wp/F7-landing` (Deliverables: the numbering and capability rules; §3.1 content resource ids, §7 the Pad grant and
  `UC_PAD_SPAWN`, §8 hangar doors, §9 `UcLanding`, `UcPad`, `UcFrameAperture`, §12.5 the route witness, §14 the contact
  gate's PIE half, §21 "a requirement on F9").
- The code at `0616667` (§1).

**Provenance in this brief.** As in F5–F8: **Sourced** when a value comes from data or from an adopted register row,
cited; **Declared** when F9 chose it, with the reason, a register row (§14) and its trigger and consequence (§15). F9
adds **no canonical rule**: every new value is presentation, input mapping, identity bookkeeping, registrar ownership
or a measurement procedure. Nothing here is a Star Citizen game value; where a value sizes something the player sees or
feels, it is F9's own and the owner may change it (§17).

## Deliverables, in order

Each PR builds, has its own exit (§13), advertises only what it completes and needs no later PR's code.

1. **PR 1 — Session content and ship identity (independent of WP-F7).** One live session per game instance, bound to
   the registrar, created from the scenario's recorded bundle (§2); bundles staged for packaged builds; the identity
   ledger: requested ids reserved across all producers, exclusive identity requests per lane, receipt recovery,
   fail-closed unknown outcomes and teardown (§3.1–§3.5); registrar incarnation handles and ship resource kinds,
   retirement and detach cleanup (§3.6, §9.1), which change `ucsim` (registrar, session, host) and
   `uc-rules/src/grants.rs`; the `/sim/record` facility (§10.1); the content queries for vehicles, environments, content
   frames, destinations, bodies and seats (§9.2); the lane queue as the only submission path with typed provenance
   (§8); RPC routes for ad hoc ships at canonical poses (§3.7).
   **PR 1's pre-F7 contract:** only ships created by `/sim/ship/create` at a canonical pose get an identity; scenario,
   Garage and `/ship/spawn` ships stay **local** (`SCGrants::IsLocal`, the immediate arbiter, Unreal placement), exactly
   as on `main`; the content query has no pad kind; nothing reads a pad resource id or `IN_PAD_VOLUME`.
   **Exit:** every identity item of F0's check with RPC-created real-pack Golems (§13 PR 1).
   *Needs:* F1, F4, F5, F6, F10 (merged). World-less scenarios have no bundle until WP-F8 PR 1 and keep the built-in
   content.
2. **PR 2 — Placement, input and publication-driven presentation.** Scenario, Garage and ad hoc placements through
   `UC_PAD_SPAWN` under F7's pad grant, or `UC_CREATE` (§3.8); the content query's pad kind; flight, quantum,
   landing-request and hangar-door input as commands, and the scripted test transport (§4); ship actors posed from
   publications at render rate (§5); thruster effects from the actuation summary (§5.4); the ship-driver extension
   point in the shared plugin; the presentation-independence test and its negative controls (§8). **Exit:** §13 PR 2.
   *Needs:* PR 1, WP-F7 PR 2 (`UC_PAD_SPAWN`, `UC_PAD_LEASE`, `UcPad`, `UcLanding`, content resource ids,
   `IN_PAD_VOLUME`).
3. **PR 3 — Origin following, environments at world frames, the HUD.** The presentation anchor and rebasing (§6.1–
   §6.3); every environment level and the terrain level placed at its world frame, and levels on moving relative frames
   (§6.4); spinning frames and the sun (§6.5); the HUD (§7); content-frame doors presented; the `/sim` routes WP-F7
   Part B and F11 drive the in-game route with (§10.2). **Exit:** §13 PR 3. *Needs:* PR 2.
4. **PR 4 — Measurement and the flight-feel session.** The bridge-cost, presentation-cost, latency and frame-time
   measurements (§11); the Gladius scenario; the trip flown in PIE; the owner's flight-feel session and its record in the
   register (§12); `viewer/verification/WP-F9.md`. **Exit:** F0's check (§13 PR 4). *Needs:* PR 3; for the whole trip,
   WP-F7 PR 2 (touchdown) and the owner's answer to WP-F6 §16 (the middle leg, F6 PR 3 or F7 §12.4).

Each PR updates the documents whose contract it changes, at that PR (§16), and the register rows it brings in (§14).

**Numbering** (WP-F7's rule, Deliverables, applied to F9). F9 adds no pack section, command, event, registry encoding,
checkpoint or `RULES_VERSION`.
- **Registrar resource kinds** (the `kind` of `grant_submit` and `grant_read`, today `UC_SEAT` 1 … `UC_LIFT` 8) are
  allocated like commands, at the first PR that introduces them: F9 PR 1 plans **`UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10,
  `UC_SHIP_LIFT` 11**; if another package's kinds merge first, F9's take the next three, in this order. The ship's flight
  control under a handle is internal to the registrar and has no caller-visible kind.
- **Capability bits are fixed now, whatever the merge order:** `UC_CAP_INCARNATION` = 2,097,152 (2²¹) and
  `UC_CAP_CONTENT` = 4,194,304 (2²²). 65,536 is `UC_CAP_FP_MODE` (#105), 131,072 and 262,144 are WP-F8's, 524,288 is
  WP-F7's and 1,048,576 WP-F7's conditional second bit. PR 1 asserts at compile time that every bit of the merged mask,
  WP-F7's and WP-F8's are pairwise disjoint from F9's.
- **Function slots are allocated when the first PR that introduces them merges**, appended to `UcApi` in each package's
  stated order, and never move afterwards. F9's five slots (§9) come in this order: `registrar_register`,
  `registrar_retire`, `content_count`, `content_item`, `content_id`.

  | Merge order | F9's slots |
  | --- | --- |
  | F9 PR 1 before any other package adds a slot | immediately after `lane_receipt` (the last slot at `0616667`) |
  | another package's slots merge first (WP-F8 Part B plans a sample-read call, PR 3) | immediately after that package's last slot, in F9's order |

  F9's PR description and the contracts it amends state the final offsets.
- **Record versions.** F9's two new records (`UcShipResource`, `UcContentItem`) start at their own v3.0 sizes
  and do not interact with another package's record versions. F9 grows no existing record. WP-F7's and WP-F8's read
  tiers are theirs. F9's reader asks for the highest tier the game was compiled for (§5.1).

## 1. What exists (from the code)

- **Two live sessions per game instance.** `UUCSimSubsystem` (`game/Source/UnrealCitizen/Private/Sim/UCSimSubsystem.cpp`,
  `Open`) creates an **unbound** live session on the toy content (`UCSim::ToyConfig(UC_LIVE)`), creates the toy bodies 1
  and 2 and ship 3 under requested ids, and runs the N1 Scheduling driver and the debug actor. `UUCGrantSubsystem`
  (`UCGrantSubsystem.cpp:152–168`) creates the process registrar and a **second**, registrar-bound live session on the
  same toy content for its actor (`1 + PIE instance`). Neither calls `uc_create_with_pack`. WP-F4's trusted pilot input
  (`UC_PILOT` from the registrar, `crates/ucsim/src/session.rs:45–78`) runs only in a bound session, so a ship flown by
  a seated pilot must live in the bound session.
- **Generations are per session.** Every session starts with an empty registry (WP-F1 §1) and tombstones live for the
  session, so a requested id created again in a new session is generation 1 again.
- **The registrar keys flight control by ship id**, and a seat's catalog row is needed for as long as its lease lives.
  A pilot seat's claim grants `Resource::FlightControl(seat.ship)` (`crates/uc-rules/src/grants.rs:220–251`); the
  session reads `lease(FlightControl(id))` for each live ship and keeps a *pilot floor* per destroyed **ship id**
  (`session.rs:52–74`, `host.rs:67`), and `Host::submit_pilot` coalesces queued transitions **by ship id**, dropping a
  new one whose epoch is not above the queued one's (`host.rs:293–299`). A seat claim is refused while the actor's pose
  names any seat (`grants.rs:232`). `Registrar::detach` stops the actor and leaves its held leases and pose as they are
  (`registrar.rs:250–257`). `Grants::release` (expiry calls it from `advance`), `Grants::renew` and
  `Grants::record` all index `self.seats[&id]`: release clears the actor's pose and releases flight control from that
  row, so removing a row before its lease ends would panic. `UcSeatSpec` (`records.rs:606`) is `seat`, `ship`, `pilot`:
  no generation and no seat pose. `Registrar::attach` returns the origin tick (`registrar.rs:138–149`); nothing
  identifies a session's attachment. A grant on a door or lift key is accepted for any non-zero id (`grants.rs`
  `claim`, `set`).
- **Game keys derive from the ship id alone.** `SCGrants::ShipId`, `SeatId`, `DoorId`, `LiftId` (`plugins/SCBridge/
  Source/SCBridge/Public/SCGrants.h:150–168`) hash `kind:key` strings with 64-bit FNV-1a; a ship's id is assigned once
  at placement (`ASCVehicle::GrantShipId`) through `SetPlacementShipId` / `StampPlacementShipId` /
  `StampLoadShipIdentity` (`SCViewerSubsystem.h:421–443`). A scenario's or the Garage's fleet ship is
  `FleetShipId(owner, entity)` with the class as the entity, so two placements of one class would share an id
  (`phase1_route` on `main` has two C2 placements). Pads are keyed by environment request path and bay part (`PadId`).
- **Recovery exists for the toy creates only.** `UCSim::RecoverCreate` and `UUCSimSubsystem::Recover` resolve a create
  whose receipt was lost from `uc_lane_receipt` and the baseline, with a toy-only shortcut (generation one in a fresh
  session counts as applied); test injections `InjectBusyLaneReceipts`, `InjectPartialSubmit`. The retention policy
  (`UCSimRequests.h`) never drops an unresolved request.
- **Several submission paths.** The driver's frame batch, `UUCSimSubsystem::Submit` (`/sim/submit`) and the toy-content
  creates call `FUCSimSession::Submit`/`SubmitInOrder` directly; any game code holding the session could too.
- **Admission and `sample_ns`.** In a live session only `UC_THRUST` stamps a zero `sample_ns` and expires stale input
  (`host.rs:262–274`, `UC_INPUT_LIFETIME_NS` 100 ms); other kinds keep the caller's `sample_ns` in the log.
- **Display is the toy's.** `UCSimInterp.h` interpolates two bodies along X between publications keyed by
  `published_ns`, without extrapolation. `FUCSimPublication` reads frames, entities, receipts, events, tombstones,
  motions, actuations and quantum rows at v3.3 (`UCSimSession.h`). `UcFrame` publishes a content frame's translation to
  a sixtieth of a millimetre (floor) and its orientation as an `i32` quaternion at 2³⁰.
- **Tick hooks.** `SCSimTickHooks.h`: `Latch` at `TG_PrePhysics` ahead of every vehicle and pawn, `Sample` at
  `TG_PostPhysics` before the camera manager. `UUCSimSubsystem` times both (`Bridge`, `LatchCost`, `SampleCost`,
  `/sim/metrics`); N1 measured 0.032 ms p99 (`viewer/verification/WP-N1.md`). Input-to-display series exist for the
  driver (`ToAdmission`, `ToPublication`, `ToLatch`, `ToFrameEnd`).
- **Every ucsim call goes through `UCSim::Call`** (`Public/Sim/UCSimFpMode.h`), which holds `FScopedCanonicalFpMode`
  (MXCSR `0x1F80`) for the call.
- **Placement is Unreal's.** The scenario loads the vehicle with `LoadPreparedEntity(…, FleetShipId("you", vehicle))`
  (`UCScenarioSubsystem.cpp:248`); environments are presented with `PlaceOnFloor` (`SCEnvironment.cpp:196–237`); the
  Garage finds its bay occupant from Unreal bounds. One environment is loaded at a time.
- **Thrusters.** `ASCVehicle::SetThrusterPreview` (`SCThrusterPreview.cpp:63`) drives each bound emitter's
  `User.SC.Strength` between its authored `Strength.X` and `Strength.Y`, switches to authored afterburners in Boosted
  and leaves manoeuvring emitters (`bManeuvering`) idle. Nothing ties it to motion.
- **The library is built with the reference model only** (`Host<M: FlightModel = Reference>`, `host.rs:56`).
- **Content in the game.** No pack reader in the game (the archive library is not in a packaged game) and no ABI call
  that describes content.
- **On `main`, `phase1_route`'s pilot placement is a C2 in the large station hangar**; WP-F8 PR 2 migrates it to the
  Golem on Green Glade's pad and moves the C2s to `phase1_clearance`. No scenario carries the Gladius. The prepared
  `phase1_route` bundle is 227 MB.
- **Input** is code tables (`SCFirstPersonCharacter.cpp:889–897`, `SSCViewportInput.cpp`); there is no flight input.

## 2. Session content: one bound session, loaded from the bundle (PR 1)

### 2.1 One session per game instance

- **The game instance owns one live session**, bound to the registrar, for its actor. `UUCSimSubsystem` owns the
  handle; `UUCGrantSubsystem` keeps the registrar token and its arbiter but submits and reads grants through that one
  session. The actor stays `1 + PIE instance`; only one session per actor is ever open, so a replacement closes the old
  one first. Closing detaches the actor, which retires the old session's incarnation handles and so releases its held
  ship seats and flight control (§3.6); shared leases (pads, Garage records) stay fenced until release or expiry
  (N5a).
- **At game-instance start** the session opens bound, on the built-in content, as the grant session does today (a
  **legacy session**: N5's behaviour unchanged). N1's toy debug content and Scheduling driver run only under
  `-UCSimToy` and in their own tests.
- **At scenario start**, once `FUCPrepared::Problem(Shallow)` has passed and before any ship is placed, the session is
  replaced by one created from the record's bundle (§2.2), a **bundle session**. A scenario whose record has no bundle
  keeps the legacy session, and its ships stay local.
- **Lifetime** is N1's. `/sim/restart` re-opens on the current scenario's content (a new attachment, §3.6).

### 2.2 Loading the bundle

- **Which file.** The record's `bundle.pack`, never a derived name (WP-F10 §3). The config copies the negotiated
  table's `toy_config` (rules identity and seed), sets `mode = UC_LIVE`, `pack_digest` to the record's `bundle.digest`,
  `registrar` and `actor`. `uc_create_with_pack` refuses a digest mismatch and a bundle without a required section
  (`UC_INCOMPATIBLE`); the game refuses the scenario with the code and never falls back to the toy content.
- **Off the game thread.** The read and `uc_create_with_pack` run on a background task through `UCSim::Call`; the handle
  is handed to the game thread when the task ends and used only there. The scenario stays in `Loading` meanwhile.
- **The seed** is `toy_config.seed` (Declared, §15); the session's open line logs bundle digest, rules identity, seed
  and the registrar attachment (§3.6).
- **Memory.** PR 1 records private bytes with one and two PIE clients on `phase1_route` (reported).
- **Library features.** A bundle session needs `UC_CAP_INCARNATION` and `UC_CAP_CONTENT` advertised **and** a table
  `size` covering their slots (§9.4); otherwise the game refuses bundle scenarios ("library too old") and keeps legacy
  sessions.
- **Packaged builds** (WP-F10 §3): `game/Config/DefaultGame.ini` stages `Content/SCPacks` as non-UFS, and
  `package_showcase.ps1` copies only the scenario's `bundle.ucpack` and checks its digest. The record-only startup check
  keeps the bundle in place. Packaging runs only on the owner's request.

### 2.3 Content the game needs (§9.2's queries)

The game decodes no pack. At scenario start it asks the session once and keeps the answers:
- each **vehicle**: ordinal and section id; a placement's class resolves to its ordinal by that id, case-insensitively
  as WP-F10 compares classes, and must equal the record's `vehicles` index;
- each **environment section**: ordinal, id and the content frame that binds it;
- each **content frame**: parent, exact translation in s-units and static orientation, and whether it spins (§6.2 uses
  them; `UcFrame`'s sixtieth-of-a-millimetre translation is not exact);
- each **destination**: ordinal, frame, id and `on_parent_surface`;
- each **body**: frame, reference radius and atmosphere height (§7);
- each **Seat pose** of a vehicle: ordinal and full pose id, and, once WP-F8 PR 1's `interior` section is present, its
  pilot flag;
- **PR 2 adds each pad** (WP-F7's content resource id, environment ordinal, pose id).

## 3. Ship identity (PR 1; pad placements PR 2)

### 3.1 Requested ids, reserved across producers

- **The player's fleet ship** — the scenario's primary vehicle, which is the pilot placement in a scenario with
  placements — is `FleetShipId("you", class)`, as today, and the Garage's fleet ships are `FleetShipId(owner,
  entity)`: these name fleet records.
- **Other scenario placements** are `SCGrants::Id("placement", "<scenario id>/<placement id>")` (the record's placement
  `id`, its index): stable across runs and distinct for repeated classes. They are not fleet records.
- **Ad hoc ships** get a fresh id: 64 bits from the platform's cryptographic generator, never zero; a create `DENIED`
  because the id is live draws again, at most 4 draws in all (Declared, §15).
- **Reservation.** `FUCShipIdentity` reserves a requested id for exactly one placement, across every producer
  (scenario, Garage, ad hoc RPC, cargo), from before its create is queued until the placement is `Gone`. A second
  placement asking for a reserved id is refused before anything is submitted. So the Garage refuses to retrieve the
  player's fleet ship while the scenario's pilot placement holds it ("already out", as N5's Garage refuses a fleet ship
  out elsewhere).
- The incarnation `(id, generation)` is stamped on the actor (`ASCVehicle::GrantShipId` and a new
  `GrantShipGeneration`) only after the create's matched `APPLIED` receipt (§3.3). In a bundle session the identity
  ledger is the only stamping path; the old paths stay for the viewer and legacy sessions.

### 3.2 The identity ledger and the lane queue

`FUCShipIdentity` (`game/Source/UnrealCitizen/Private/Sim/UCShipIdentity.*`, game thread) holds each placement's state:
`Requested → Applied → Stamped → Live → Leaving → Destroying → Gone`, or `Failed`, with the lane, request id, target
tick and the incarnation once proven.

**Lanes are serialized across all producers** (WP-F1 §6). `FUCLaneQueue` is the game's **only** submission path into
the session (§8). A lane is the command header's entity (WP-F1 §2), so a ship's create, destroy, demands and orders
share its lane; the ABI offers no second lane for a ship. Requests are therefore of three classes:
- **exclusive** — the identity requests `UC_CREATE`, `UC_PAD_SPAWN` and `UC_DESTROY`. While one is outstanding nothing
  else is submitted on its lane, so `uc_lane_receipt` always returns its receipt (WP-F1 §3). This costs nothing in use:
  no other command names a ship before its create is proven, and none is sent once teardown has begun (§3.5);
- **reconciled** — orders on a live ship: `UC_QUANTUM`, `UC_REFRAME`, WP-F7's `UC_ENV_DOOR` (on its aperture's lane)
  and, from WP-F8 Part B, `UC_DOOR_ORDER` and `UC_LIFT_CALL`. They interleave freely with demands and with one another.
  Their receipts are matched by `(lane, request_id)` from the publications; one lost across a resync is **not**
  recovered from `uc_lane_receipt` (a later request of the lane may have replaced it): the order is reported "outcome
  unknown" and the caller reconciles from the published state (`UcQuantum`, the entity's frame, `UcFrameAperture`,
  WP-F8's rows), never by resubmitting blindly. This is WP-F8 §7.3's "otherwise reconciliation with current state";
- **latched** — `UC_DEMAND`, and from WP-F8 `UC_WALK`. Each supersedes the previous one (WP-F4 §3); receipts counted,
  never recovered.
- Sequence and request ids increase per lane over the session. `UC_BUSY` keeps the queue in order for the next frame;
  any other failure is a session failure (§3.4).

### 3.3 Usable only after a matched `APPLIED`

- **Ownership is proven only by a terminal receipt matched by `(lane, request_id)`** — from the publication, or, when it
  was lost, from `uc_lane_receipt` — that says `APPLIED`. A baseline must then show that incarnation live before the
  actor is stamped. **The baseline alone is never proof**: a create denied because its requested id was already live
  leaves the id visible too (WP-F1 §3).
- Until stamped, the actor is a pending placement: hidden (or a debug ghost), with no registrar resource registered.

### 3.4 Lost receipts, and failing closed (WP-F1 §6 met as written)

For each outstanding exclusive request whose target tick a baseline has passed:
1. read `uc_lane_receipt(lane)`; `UC_BUSY` asks again next frame;
2. the lane's receipt is this request's: its code decides. `APPLIED` → the baseline check, then stamp; `DENIED` or
   `STALE` → the placement failed, and nothing is destroyed (it created nothing).

**No other outcome occurs in a working session.** An admitted exclusive request whose target tick a baseline has passed
has executed, so its lane holds a terminal receipt (WP-F1 §3: kept with the lane's marks), and exclusivity (§3.2) with
the reservation (§3.1) makes it this request's. A receipt of another request, or `UC_NO_DATA` after the target, is
therefore a broken invariant; a terminal session error ends everything anyway. Both are handled the same way, **fail
closed**: the game destroys nothing on the strength of a baseline, logs `UCSIM_IDENTITY_INVARIANT` with the lane and
request, and **closes the session** through N5b's `FailSession` path (grants fail closed; the scenario reports the
failure and offers a restart). A closed session's registry is gone and its attachment detached with its handles
retired (§3.6), so **no create is left live and unknown to the game: WP-F1 §6's requirement is met as written**, and
neither WP-F1 nor WP-F0 needs amending. The pre-existing-live-id negative test (§13 PR 1) checks that no destroy was
submitted before the close.

`UCSim::RecoverCreate`'s toy-only shortcut is not used in a bundle session.

### 3.5 Failed placements and teardown

- **A failed placement after a proven `APPLIED`** (the Unreal level or actor failed, the registrar refused its
  registration, §3.6) is torn down; one refused by the rules created nothing.
- **Teardown** (store, despawn, scenario end, a failed placement after stamping), in order:
  1. flight input and the ship's reconciled orders stop (a latched demand lapses within its hold);
  2. its members leave: a seated pilot stands (the seat released through its cleanup handle, which releases flight
     control), and from WP-F8 PR 4 walkers aboard leave by the rules' own commands;
  3. its held door and lift grants are released, its claims in flight abandoned (N5b's handles);
  4. `UC_DESTROY` under the proven incarnation's fence, exclusive on the lane;
  5. after the tombstone, the incarnation's handle is retired in the registrar (§3.6), which also releases anything
     still held under it.
- **A denied destroy** (WP-F1 §1: members still aboard) is retried when a later publication shows the ship's frame
  without members, never on a timer. A destroy `STALE` (already gone) completes the teardown.
- **Scenario end and session close** run teardown for every live placement; whatever is pending when the session
  closes ends with it, and the registrar's detach cleanup (§3.6) releases whatever was still held.

### 3.6 Incarnation handles in the registrar (`ucsim`, `uc-rules` grants; `UC_CAP_INCARNATION`)

Generations restart in every session (§1), and two PIE clients each place their own copy of a fleet ship (WP-F8 §18:
"two sessions placing the same ship each have their own copy; seat and flight keys are F9's per-session incarnation
keys"). So a bundle session's ship resources belong to **an incarnation handle the registrar allocates**, never to a
hash or to the ship id.

- **The handle.** `registrar_register(session, ship, generation, rows, count, &handle)` (§9.1), called when the
  incarnation is stamped, allocates `h`: a **registrar-wide counter from 1, never reissued** for the registrar's
  lifetime (refused when it would pass 2⁴⁰ − 1; at one incarnation a second that is about 34,800 years). The registrar
  records `h → (attachment of the calling session, ship, generation)` and the ship's resource rows. Two sessions
  registering the same `(ship, generation)` get different handles; a restarted session gets a new one.
- **Resources and ids.** Each row is a ship seat (with its `Seat` pose ordinal and pilot flag), a ship door or a ship
  lift, with an `index` (a seat's pose ordinal; a door's or lift's ordinal in the actor's doors or lifts, stable for
  the actor's, and so the incarnation's, lifetime). It is addressed with the kinds `UC_SHIP_SEAT`, `UC_SHIP_DOOR`,
  `UC_SHIP_LIFT` (§Numbering) and the resource id **`(h << 24) | index`**, `index < 2²⁴`: a bijection, so two resources
  never share an id, and the new kinds are a namespace of their own, disjoint from every legacy and shared key (`UC_SEAT`,
  `UC_DOOR`, `UC_LIFT`, `UC_PAD`, `UC_GARAGE`). No hash, so no collision policy: the id is the resource.
- **Flight control** of a pilot seat is `ShipFlight(h)`, internal to the registrar (no caller kind): a pilot-seat claim
  takes it with the seat, a release or expiry releases it with the seat, as `FlightControl` today.
- **Trusted pilot input** (amends WP-F4 §3's mechanism for registered ships; the legacy path unchanged). The session
  keeps `(ship, generation) → h` from its registrations. At each step, for a live ship with a handle it reads
  `lease(ShipFlight(h))` and queues `UC_PILOT` when that epoch exceeds the ship's stored pilot epoch. **No pilot floor is
  consulted**: `ShipFlight(h)` exists only for this incarnation, whose pilot epoch starts at zero (WP-F4 §3: "a new
  incarnation has no pilot"), so a re-created ship's first grant (epoch 1) applies. **Pending transitions are coalesced
  by `(ship, generation)`** for registered ships: a queued transition of an older generation stays queued and executes
  `STALE` (WP-F1 §2), and never suppresses the new incarnation's. Ships without a handle (legacy sessions, the corpus)
  keep `FlightControl(ship)`, the per-id floor and per-id coalescing exactly as at `0616667`.
- **Strict actors fail closed.** A bundle session attaches its actor **strict**. A strict actor may not use `UC_SEAT` or
  `UC_LIFT` (refused at admission, `UC_INVALID`); its ship resources are the `UC_SHIP_*` kinds, granted only when the
  handle exists **and belongs to its own attachment**. Pads (WP-F7's content resource ids), Garage records (`FleetId`)
  and environment doors (`UC_DOOR`, request-path keys, WP-N5) stay **shared**, as today. The ownership check runs in
  `Grants::apply`, so a retirement between admission and decision still denies.
- **Retirement** (`registrar_retire(session, ship, generation)`, §3.5 step 5; WP-F8 B4: "F9 reclaims destroyed
  incarnations'"), under the registrar's lock, in one step: every lease held under `h` is released **now** through the
  existing release path — a held seat clears its holder's pose (walking, pose epoch + 1) and releases `ShipFlight(h)`,
  using the seat metadata still present (`Grants::release` indexes it) — and then the handle, its rows and every lease
  row under it are removed. Nothing of `h` remains. A later request naming `h` (a delayed old claim, set, use, renew or
  release) finds no handle and is **denied**; handles are never reissued, so it can never reach a newer incarnation. A
  holder whose release arrives afterwards gets "not granted" with its authoritative pose walking, which N5b already
  treats as a walking baseline. Retiring an unknown or foreign incarnation is `UC_INVALID`; retiring one already retired
  is `UC_OK` with nothing done (the session remembers which of its incarnations it retired).
- **Detach cleanup.** Closing or replacing a session detaches its actor (`Registrar::detach`). For a strict actor,
  detach now also **retires every handle of that attachment** as above (held ship seats released, the actor's pose
  walking, ship flight control released, everything under the handles removed). Shared leases (a pad, a Garage record)
  keep N5a's rule: fenced until release or expiry. So a restarted or replacement session's actor holds no ship seat and
  can claim at once (`grants.rs:232` sees a walking pose).
  - **Busy:** detach takes the registrar's blocking lock, as `stop` already does, so it never returns `UC_BUSY`; it runs
    inside `uc_stop`/`uc_destroy`, which the game calls before opening the replacement.
  - **Failed:** if the registrar is poisoned (a panic inside it), the cleanup is not trusted: the close reports
    `UC_POISONED` and the grant subsystem fails the instance closed (the denying arbiter, N5b), so no replacement session
    opens on a registrar whose seats may still name the actor. The registrar is recovered only by destroying it when its
    last session closes (N5a).
  - **Expiry first:** a seat whose lease expired before the close (a stalled game) was already released by expiry, with
    its metadata present; detach finds nothing held under it.
- **Bounds** (coordinated with WP-F8 B4's caps). Only **live** handles hold memory: a retired handle and everything under
  it go at once, and detach retires the rest. Per registrar: at most **65,536 live handles** and **65,536 ship resource
  rows**, the rows counted inside WP-F8 B4's 65,536 seat-catalog rows and their leases inside its 65,536 leases once B4
  lands; at most **256 rows per handle** (§9.1). Requested bytes: a handle entry 48 bytes, a row 24 bytes, so at most
  4.5 MiB for the two tables at their caps, besides the leases B4 bounds. A registration beyond a cap is refused
  (`UC_FULL`), and the placement fails (§3.5).
- **What this guarantees.** A re-created ship (`generation + 1`, or generation 1 in a restarted session or in another PIE
  client) has a new handle and so new seats, flight control, doors and lifts: it inherits no lease, door value, lift
  state or pilot epoch. A delayed operation of the old incarnation is denied by the registrar (no such handle) or is
  `STALE` in the session (an old generation; an old pilot epoch). One session can never retire or use another's handles.
- **The races that stay shared, explicitly:** pads, Garage fleet records and environment doors across sessions, and every
  N5 resource in legacy sessions (the Authority gate's seat race runs there and in the arbitration corpus). A bundle
  session's ship seats, flight control, doors and lifts are per session in Phase 1; sharing them is WP-F8's Phase 2
  follow-up.

### 3.7 Ad hoc ships (PR 1)

`/sim/ship/create` takes a vehicle class, a content frame, a position in millimetres and an orientation: the RPC
caller is an input source, like a player, and the pose is canonical (never an Unreal transform). It is `UC_CREATE`
under §3.1's id. Before WP-F7 PR 2 nothing checks pad volumes; after it, a create inside one is `IN_PAD_VOLUME`, a
failed placement (PR 2's tests).

### 3.8 Placements on pads (PR 2)

- **Scenario placements** (`placements`, WP-F10 §3): each spawned by `UC_PAD_SPAWN` (WP-F7 §7.3) after the game holds
  the pad's grant: claim `UC_PAD` with the pad's resource id (§2.3), wait for `UcPad` to show this actor at the granted
  epoch, then submit with `pad_epoch` = that epoch, `content` = the vehicle ordinal, §3.1's requested id on its lane,
  and `facing` 0 (Declared, §15). The lease is released once the receipt is in, unless the ship stays under grant (the
  Garage). Refusals are WP-F7's codes 1–13, by name.
- **The primary vehicle of a scenario without placements** (`c2_hangar`, `golem_showcase`, once WP-F8 PR 1 gives them a
  bundle): the start environment's pads that `UcPad` marks usable; exactly one → spawn there; otherwise the scenario is
  refused naming the pads, unless the definition names one in the new optional `player.vehicle_pad` (a pad pose id;
  amends WP-F10 §2) (Declared, §15).
- **The Garage** places by `UC_PAD_SPAWN` on the bay's pad under the pad grant it already claims; **its bay occupant**
  is `UcPad.occupant` (WP-F7 §7.4), never Unreal bounds; store is §3.5's teardown under the fleet fence.
- **`/ship/spawn` and cargo scenarios' extra vehicles** become §3.7's creates at the poses their definitions give,
  converted once from the definition into the environment's content frame.
- **The resting pose** is WP-F7's `landing::rest`, inside `UC_PAD_SPAWN`; the game computes no ship pose.

## 4. Input becomes commands (PR 2)

### 4.1 The live sampling policy (`UC_DEMAND`)

- **Who.** Only while the local player is seated in a pilot seat of a stamped incarnation and holds its flight-control
  grant (N5b, `GetSeatGrant`): `pilot` = the session's actor, `flight_epoch` = the grant's epoch, header subject
  `(id, generation)`, frame and frame epoch zero (WP-F4 §3).
- **Cadence.** At the sample hook, one demand per frame in which `NextTargetTick()` has advanced since the last demand,
  targeting that tick, from the input sampled in that frame (`sample_ns` = the frame's sample time). At most one per
  tick; at frame rates below 60 Hz one per frame.
- **Hold.** `H = clamp(2 × the ticks the previous frame spanned, 6, 30)` ticks (Declared, §15: 6 ticks, 100 ms, at 60 Hz
  and above, as WP-F8's `UC_WALK`; at 8 fps a frame spans 7.5 ticks and the hold 15, so the demand never lapses between
  frames). A stall longer than `H` lets it lapse to zero and the reference model brakes towards rest (WP-F4 §3); the HUD
  shows the lapse.
- **Mapping.** Each axis is a signed fraction in `[−1, 1]` after the binding's dead zone and curve (owner question 1);
  the demand is `round(fraction × 10⁶)` ppm, so the mapping holds no ship value. Modes: SCM, boost (held), precision
  (toggled). In precision mode the linear demand is in v-units: `round(fraction × P × 60,000)` with `P` = 1,000 mm/s at
  full deflection (Declared, §15).
- **What is never sent:** a value derived from an Unreal pose, trace, physics result or interpolation (§8).

### 4.2 The scripted test transport (deterministic, separate from §4.1)

For repeatable runs (the independence test, the measurements, the PIE trip), `/sim/flight/intent` takes a **tick-addressed
intent log**: for each tick `k`, the input fractions, mode and the orders due at `k`. The transport, not the frame:
- submits every command for tick `k` with `target_tick = k`, **at least `L` = 60 ticks ahead** of the sealed tick
  (a comparison input, Declared, §15), in one batch in a fixed order (lane id, then kind, then the log's order), with
  `sample_ns` = 0. Demands and reconciled orders on one lane interleave freely (§3.2): an order at `k`, a demand at `k`
  and another order at `k + 1` are all admitted up to 60 ticks ahead, and each receipt is matched from the publication
  of its tick;
- keeps exclusive (identity) requests out of the compared window: spawns and creates happen in setup, destroys after
  it, so exclusivity never stalls the stream;
- fails the run on any `UC_LATE`, or when a stall leaves less than the lead (reported, never retargeted);
- performs the registrar-dependent steps (pad and seat claims) **before** the compared window and the releases after
  it; inside the window the held leases renew, which logs no command (WP-F4 §3: a renewal emits no `UC_PILOT`).
So the admitted log and every tick's state do not depend on frame rate or presentation. The live policy (§4.1) is
tested on its own (§13 PR 2).

### 4.3 Quantum orders (`UC_QUANTUM`)

Spool, Unspool, Target (a destination ordinal chosen in the HUD), ClearTarget, Engage and Abort, **reconciled** on the
ship's lane (§3.2), with `pilot` and `flight_epoch` as for the demand. The outcome is shown from the matched receipt —
`APPLIED`, or WP-F6 §4.4's code name (`result = (21 << 32) | code`) — and the drive's state from `UcQuantum`. A receipt
lost across a resync is shown as "outcome unknown" and the drive's state from `UcQuantum` decides what the pilot sees;
nothing is resubmitted automatically.

### 4.4 Landing and hangar doors (WP-F7)

- **Landing request**: a binding claims the Pad grant of the pad selected in the HUD (by default the nearest usable pad
  of the current environment, from `UcPad`), renews it while held (N5b) and releases it after touchdown or on cancel.
- **Hangar door**: a binding sends `UC_ENV_DOOR` (WP-F7 §8) for the selected aperture, reconciled on its lane from `UcFrameAperture`.

### 4.5 Bindings

Flight, quantum, landing and door bindings are a code table in the game module, like the first person's, active only
while piloting; keyboard and mouse first (owner question 1). F9 never writes `*/Config/DefaultInput.ini`.

## 5. Presentation from publications (PR 2)

### 5.1 What is read

The latch reads every publication since the cursor at the highest tier the game was compiled for (v3.3 today; WP-F7's
and WP-F8's tiers when they merge). For each new tick the presenter keeps: the frames (orientation; spinning frames per
tick), each entity's exact motion (`UcMotion`), orientation, membership epoch and generation, and each ship's actuation
and quantum rows. The history holds **64 ticks** (Declared, §15; WP-F8 B3's link history), dropped whole at a resync.

### 5.2 Time

- Ticks are placed on **the scheduler's timeline** (`DeadlineOf(k)` from `uc_schedule`), not at `published_ns`; a debt
  reset starts a new timeline and the presenter snaps to it.
- **Display time** = the frame's sample time minus `D` = **one tick** (Declared, §15). Past the newest tick the presenter
  extrapolates by the newest exact velocity and angular velocity for at most `E` = **2 ticks**, then holds.
  `uc.Present.DelayTicks` (0–2) lets the session compare variants (§12).

### 5.3 Poses

- **At a tick instant** the presented pose is the canonical one, converted by §6.2's arithmetic. **Between two ticks** of
  the same incarnation in the same frame: position linear between the two converted points (the integrator moves the
  exact position by the tick's velocity, WP-F4 §2, so the chord is the canonical path), orientation by shortest-arc
  slerp. Spinning frames are interpolated the same way.
- **Across a canonical reframe** (the entity's membership epoch differs between tick `k − 1` and tick `k`; the reframe
  happened inside tick `k`: a command in stage 1, a crossing in stage 6, an arrival). The same-instant poses either
  side of a reframe are the rules' end-of-tick position in the old frame and the carried one in the new frame, and only
  the second is published. So the game does not try to separate the carry error from the tick's motion:
  - **what is shown** (Declared, §15: blend): every tick instant is exact (tick `k − 1` through the old frame's chain,
    tick `k` through the new frame's, both into the current anchor with each tick's own frames, §6.2); between them the
    crossing tick is interpolated like any other, linearly in the anchor frame. Immediately before the crossing tick
    the display is the ordinary chord from `k − 2` to `k − 1`. Nothing snaps; the carry error, if any, is spread over
    that one tick's chord;
  - **its size is bounded, not measured in the game**: the carry error is at most the links' bound (WP-F3 §6 for
    content links; WP-F5 §2.4 for body links, about 2.8 mm one way at Hurston's 2,000 km grid), so the crossing chord
    departs from the old frame's own chord by at most that bound at any display time. The game logs each crossing's
    tick, frames and that bound (`present_crossing`);
  - **the same-instant comparison is the test's** (§13 PR 2): an offline white-box session exposes the rules'
    end-of-tick old-frame position `p_old(k)` beside the published `p_new(k)`; a 256-bit oracle converts both into the
    anchor with tick `k`'s frames; their difference is the carry error (motion excluded, since both are at instant `k`),
    checked against the bound, and the presented chord is checked against the old-frame chord within it.
- **An anchor change at the crossing** (the player's own frame changed): both ends of the crossing tick are converted
  into the **new** anchor, which exists at tick `k − 1` (content frames are permanent).
- **A lifetime break** (generation differs, or the entity absent at one end) is never interpolated.
- **Ship actors.** `ASCVehicle` is posed at the interpolated pose in the anchor frame, in Unreal's convention: pack
  millimetres ÷ 10 = centimetres on the same axes (the contact gate's mapping, `UCContactGateTests.cpp:496`). Ship
  components are movable.
- **The ship-driver extension point** (`plugins/SCBridge/Source/SCBridge/Public/SCShipDriver.h`, new): `ISCShipDriver`
  claims a vehicle; while claimed, the viewer's placement paths (`PlaceOnFloor`, bay placement, Garage and Ship Link
  moves) do not move it. The plugin knows no session; the viewer registers no driver and behaves as before.
- **Entities without an actor** are drawn by the debug actor when `/sim/debug` is on.

### 5.4 Thruster effects (WP-M4) from the actuation summary

F4: "F9's thruster effects and HUD read only [the actuation summary] and the published motion, never model internals.
Mapping an axis to the thruster ports that show it is presentation data, kept outside the model."
- **Per emitter**, at bind time, from the ship's authored data only: its **thrust direction** `d` (unit, ship frame), the
  negative of the plume direction of its effect's mount (the helper the exporter binds, with the effect's authored
  offset), and its **lever** `r` from the ship's pivot (Declared, §15: the data gives no thrust vectors, F0 "Still
  open"; the centre of mass is unknown, N3 §4).
- **Per tick**, from `UcActuation.applied` (ppm, body frame): `a` = linear ÷ 10⁶, `α` = angular ÷ 10⁶;
  `s = clamp(max(0, d · a) + max(0, n̂ · α), 0, 1)` with `n̂ = (r × d) ÷ |r × d|` (zero when `|r × d|` is below 1 % of
  `|r|`). `User.SC.Strength` = `Strength.X + s (Strength.Y − Strength.X)`; below 1 % of the range the emitter idles.
- **Boost.** In `UC_MODE_BOOST` main emitters with an authored afterburner (`bBoost`) use it while `s > 0`.
- Effects follow the interpolated actuation. Ship Link's preview stays a manual override for a parked ship and is off
  while a driver owns the ship.

### 5.5 Landing gear and doors

Gear is always deployed in Phase 1 (WP-F7). Content-frame apertures are posed from `UcFrameAperture.open` through the
game's door path (PR 3). Ship doors and lifts keep N5b's registrar path, under §3.6's handle ids, until WP-F8 PR 4 maps them.

## 6. Unreal's origin follows the player's frame (PR 3)

### 6.1 The anchor

- **The player** is the local walker once WP-F8 PR 4 creates one, otherwise the ship the player is seated in, otherwise
  the scenario's primary vehicle.
- **The anchor frame `A`** is the nearest **content frame** among the player's frame and its ancestors (ship frames
  skipped) (Declared, §15). It changes only on a **committed** frame change of the player; interpolation never changes
  it. **Unreal's axes are `A`'s axes.**
- **The anchor offset `o`** is a point of `A`, in whole metres (a multiple of 3,600,000,000 s-units).

### 6.2 The arithmetic

Inputs, all exact: an entity's position `p` in its frame (`UcMotion`: `pos_mm × 3,600,000 + s_um3600` s-units, `i128`);
a content frame's translation `T` in its parent (§2.3's content answer, `i128` s-units; WP-F3: exact to s-units); a ship
frame's translation = its ship's exact position; each frame's orientation quaternion `q` (`i32`, 2³⁰: static frames from
the content answer, spinning ones from the tick's `UcFrame`, ship frames from the ship's view).
- **Rotation matrices are the rules'.** For each link the presenter computes WP-F4 row 5's matrix from `q` exactly as
  the rules do: the numerators at 2⁶⁰ scale in 64-bit integers (each product of two 2³⁰ components fits), then
  `round_half_away(numerator × 2³⁰ ÷ q·q)` in 128-bit integer arithmetic (the platform's 128-bit multiply and divide, or
  a two-word routine), giving integer entries at 2³⁰. A unit test compares every entry with `uc_rules` for the route's
  frames and for random canonical quaternions.
- **Path.** Let `A = F₀ ⊃ F₁ ⊃ … ⊃ Fₙ = X` be the chain from the anchor down to `p`'s frame (frames outside `A`'s
  subtree: the next bullet). The presented offset is
  `v = (T₁ − o) + R₁ (T₂ + R₂ (… (Tₙ + Rₙ p)))`, evaluated **innermost first**:
  1. `w ← p` (`i128`);
  2. for `i = n … 2`: `w ← Tᵢ + round_half_away(Rᵢ w ÷ 2³⁰)` in 256-bit integers (`|Rᵢ| ≤ 2³⁰`, `|w| < 2¹²⁶`);
  3. the top link: `v ← (T₁ − o) + round_half_away(R₁ w ÷ 2³⁰)`, the subtraction exact in `i128` (with `n = 0`, `v = p −
     o`).
  This is the rules' own up-carry (WP-F4 row 9, half away per link), so a tick's presented pose equals the canonical
  carried position exactly, in s-units, with `o` removed before anything is rounded to binary64.
- **Frames outside `A`'s subtree** (a sibling environment, a site under another branch). Let `C` be the deepest common
  ancestor of `A` and `X`, with chains `C ⊃ A₁ ⊃ … ⊃ Aₘ = A` and `C ⊃ X₁ ⊃ … ⊃ Xₙ = X`.
  1. **Up to `C`, both sides, with the rules' up-carry** (steps 1–2 above, all links, `i128`/256-bit): `P = up_C(p)` and
     `O = up_C(o)`, the anchor offset carried as a point of `A`. Every large translation of either chain enters these
     sums exactly.
  2. **Cancel exactly in `C`:** `d = P − O` (`i128`, exact). The large translations shared above `C`, and those of the
     two chains, cancel here before anything is rotated down.
  3. **Down into `A`'s axes, as a displacement** (no translations): for `j = 1 … m`, `d ← round_half_away(R_{Aⱼ}ᵀ d ÷
     2³⁰)` in 256-bit integers, with the transposes of the same row-5 integer matrices. A displacement needs no
     translation, so nothing large is rotated after the cancellation.
  4. **To Unreal** as above.
  **Bound.** Steps 1–2 are the rules' arithmetic exactly; step 3 adds at most one s-unit per link plus the row-5
  matrices' departure from orthogonality (relative 2⁻²⁹) on `|d|`, which for anything shown (within `D_vis` = 200 km,
  §6.4: `|d| ≤ 7.2 × 10¹⁷` s-units) is at most about 0.4 mm. The 2 cm placement target holds with margin. Orientation:
  the composed rotation in binary64 from the same integer matrices. Tests (§13 PR 3): sibling frames 1 km apart under
  ancestors rotated by large angles and translated by 2⁸⁰ s-units, and the route's real siblings (Green Glade's exterior
  and its large hangar), against an independent 256-bit oracle (within the bound) and the 2 cm target.
- **To Unreal:** `v ÷ 36,000,000` cm per axis (an s-unit is 1/3,600 µm), one binary64 conversion and one division.
  Within the 10 km rebase radius `|v| ≤ 3.6 × 10¹³ < 2⁵³` s-units, so the conversion is exact and only the division
  rounds (relative 2⁻⁵³); beyond it the conversion rounds too (relative 2⁻⁵³). Orientation: the composed quaternion
  product in binary64, normalised.
- **Bound.** Within the rebase radius the presented position of a tick equals the canonical carried position to the
  binary64 conversion (below 1 nm); everywhere it differs from an exact real-number evaluation with the same rounded
  matrices by at most one s-unit per link. Tests (§13 PR 2): large rotated offsets — the Lorville hangar through city and
  Hurston with Hurston spinning, at 2⁸⁰ s-units from the root, and random chains of depth 16 — against a 256-bit oracle
  written from this section, equal in s-units.

### 6.3 Rebasing and anchor changes

- When the player's presented position is farther than **`R_rebase` = 10 km** from `o` (Declared, §15), `o` moves to
  the player's position floored to whole metres in `A`. On an anchor change, `o` is the player's position in the new
  `A` floored the same way.
- Every tick is converted with the current `(A, o)` (both ends of an interpolation alike), so a rebase moves nothing on
  screen.
- **Translation-only changes** (a rebase, or an anchor change whose axes are unchanged) shift every loaded level and
  actor by the offset change with `ULevel::ApplyWorldOffset` (the engine's world-shift path; PR 3 first verifies on the
  fork that it moves static Nanite, Lumen and MegaLights content without making it movable, and falls back to the
  re-pose below if not), once, before the latch's presenter poses anything.
- **An anchor change that rotates the axes** re-poses each loaded level with its new streaming transform (hidden, set,
  shown again): a hitch, measured (§11).
- `(A, o)` are presentation and are never sent (§8).

### 6.4 Environments and terrain at their world frames

- **Every environment** of the record is streamed at scenario start (WP-F10 §9). Its streaming transform is
  `U(A ← F) · level_from_authored⁻¹`, `F` the environment's content frame, `U(A ← F)` §6.2's chain for `F`'s origin and
  axes, `level_from_authored` the record's translation (WP-F10 §6).
- **The terrain level** (WP-F10 §7) is placed at its recorded `frame` the same way.
- **Frames outside `A`'s subtree** (nearby siblings included) are placed by §6.2's common-ancestor procedure, with its
  bound.
- **Levels on a moving relative frame.** A level whose transform relative to `A` changes with time — a spinning frame on
  its path from the common ancestor that is not also on `A`'s (a body-fixed site seen from outside the body's frame) —
  would need its static content rotated every tick. It is **hidden** (Declared, §15), counted
  (`present_levels_hidden_moving`), and logged when it would otherwise be visible. On the route this does not arise:
  Hurston's sites are more than 200 km from any point outside its 2,000 km grid. Levels whose relative transform is
  constant are posed once per anchor change.
- **Visibility.** A level with constant relative transform is visible while the nearest point of its bounds lies within
  **`D_vis` = 200 km** of the player (Declared, §15).
- **Single-environment runs** (WP-F7 §14's `-Pad`, `contact_gate.ps1 -Environment`) load only the selected environment,
  at its world frame.
- **The gate's mapping.** `UCPresent::ToWorld(frame, s-units)` and `ToCanonical(world cm)` (comparison and automation
  only, never into a command) replace the gate's `actor transform × (p_mm ÷ 10)`; WP-F10's gateway witness is re-run
  through them.

### 6.5 Spinning frames and the sun

- A spinning frame is interpolated per §5.3; with `A` inside the body, the body's sites are static and the star moves.
- **The sun.** An environment level's directional light (when it has one) is oriented from the star frame's origin
  every frame, its intensity and colour authored. If it is not movable it is made movable at load; that light's cost is
  reported (§11). No static component is moved per frame.
- Hurston beyond the terrain patch, atmospheric scattering and the star's disc are out of scope.

## 7. The HUD (PR 3)

Our own design (the owner's rule), in the game module (`Private/UI/Flight/`), a hand-written `USTRUCT` view model
refreshed once per publication, drawn with `SCHudPaint`/`SCHudStyle`. It reads only publications, §2.3's content answers
and the local input state:
- **Flight:** speed in the parent frame, the mode, the pilot and flight-control state, the six demanded and applied bars
  (`UcActuation`), "demand lapsed" (§4.1).
- **Environment:** the current frame's name, altitude above the nearest body ancestor (presented distance from the body
  frame's origin minus its reference radius; presentation only, within 1 mm of the rules' WP-F5 F5-2 radius), inside the
  atmosphere when below the body's atmosphere height.
- **Quantum** (`UcQuantum`): state, spool, target name, calibration %, the flags as words, in transit the travelled and
  total distance and the time to arrival, cooldown, the last order's outcome by name.
- **Landing** (WP-F7): the selected pad, its holder and epoch (`UcPad`), the request's state, `UcLanding`, the hangar
  doors.
- Layout and content are the owner's to review (owner question 4). Gravity and density are not shown.

## 8. Nothing flows back into simulation state

**The rule** (`docs/04-persistent-universe.md` §2, §3): no gameplay mutation outside a core command, and never Unreal
mutating sim state or answering a canonical query.

**One enforced submission path (PR 1).** `FUCSimSession::Submit` and `SubmitInOrder` become private to the session
wrapper, callable only by `FUCLaneQueue` (a friend). Every producer — the identity ledger, flight input, quantum orders,
landing and door orders, the scripted transport, `/sim/submit`, the toy content under `-UCSimToy` — goes through the
queue. The corpus runner keeps its own offline session and never touches the game's. Every request the queue submits is
recorded `(lane, request_id, kind, producer)`.

**Typed canonical provenance (PR 1).** The command builder (`Private/Sim/UCCommandBuilder.cpp`) takes only values of the
`UCCanon` types, whose constructors are private and whose friends are the sources allowed by the rule:

| Type | Constructed only by |
| --- | --- |
| `FCanonIncarnation`, `FCanonFence`, `FCanonEpoch` | the publication reader and the registrar outcome reader |
| `FCanonContent` (vehicle, destination, pad, frame ordinals and ids) | §9.2's content queries and the record reader |
| `FInputFraction`, `FInputMode` | the device input sampler and the scripted transport (§4.2) |
| `FCallerPose` | the RPC parser for `/sim/ship/create` (an external input, logged as such) |

Presented values (`FVector`, `FTransform`, the anchor, interpolation results, traces) have no conversion into them.

**Audit (PR 1).** Every command event of the session's publications with a non-zero `request_id` must match a queue
record; an unmatched one is a bypass, counted and failed in every automation run.

**Independence (PR 2, extended in PR 3).** One intent log through §4.2's transport, run four times — at 60 fps, at 30
fps, with every presented actor's collision and the presenter's interpolation disabled, and with `D` = 0 and 2 — gives
the same admitted command log and the same state hash at every tick of the window.

**Negative controls (PR 2).** Each must be detected, or the harness is broken:
- a test-only leak (`uc.Present.LeakTest`) adds the presented ship position's sub-millimetre part, as ppm, to each
  demand through a test-only `FInputFraction` constructor: the four runs must diverge, naming the first differing tick
  and command;
- a test-only raw submit outside the queue: the audit must report it.

## 9. ABI additions (`ucsim`, PR 1; the pad kind PR 2)

No v3 record grows and nothing in the canonical rules changes (no encoding, checkpoint, `RULES_VERSION` or corpus
change). Slots are appended per §Numbering. Every new record is little-endian, 8-byte aligned, asserted in Rust and C,
and staged with the generated header.

**Common rules for every new slot.**
- **FP mode first:** in another mode the call returns `UC_BAD_FP_MODE` before reading any argument and **writes
  nothing** (no handle, count, item, byte or `required`).
- **Arguments:** a null pointer with a non-zero count or capacity is `UC_INVALID`; a null output pointer that the call
  must write is `UC_INVALID`; a record whose `size` is not its published size, or whose `version` is not 3, is
  `UC_INVALID`; every reserved field must be zero.
- **Outputs on failure:** a failed call writes nothing to any output, with **one exception**: `content_id`'s
  `UC_TOO_SMALL` writes `*required` (and nothing to `bytes`). A sizing call passes `bytes` null with `capacity` 0: it
  returns `UC_TOO_SMALL` with `*required` set, or `UC_OK` with `*required` = 0 for an empty id.
- `UC_BUSY` as everywhere (a nonblocking registrar slot finding the registrar locked writes nothing).
- **Tests** (§13 PR 1): guard bytes around every output for `UC_OK`, `UC_TOO_SMALL` (only `required` changed), every
  `UC_INVALID` case, `UC_FULL`, `UC_BUSY` and `UC_BAD_FP_MODE` (nothing changed).

### 9.1 Incarnation handles (`UC_CAP_INCARNATION` = 2,097,152)

| Slot | Contract |
| --- | --- |
| `registrar_register(session, ship u64, generation u32, rows *const UcShipResource, count u32, handle *u64) → u32` | the session must be bound and its actor strict (a bundle session), and `(ship, generation)` a live ship of that session; atomic: on `UC_OK` a new handle is allocated (§3.6) and `*handle` written, else nothing changes; `count` 1 to 256; `(kind, index)` pairs distinct; `UC_FULL` when a cap of §3.6 would be passed; registering the same `(ship, generation)` again in the same session is `UC_INVALID` (one handle per incarnation) |
| `registrar_retire(session, ship u64, generation u32) → u32` | §3.6: releases what is held under the handle and removes it; the session's own incarnations only (`UC_INVALID` otherwise); a second call `UC_OK`, nothing done |

`UcShipResource` (24 bytes): `size u32` (0), `version u32` (4), `kind u32` (8: `UC_SHIP_SEAT`, `UC_SHIP_DOOR`,
`UC_SHIP_LIFT`), `index u32` (12: below 2²⁴), `pilot u32` (16: 0 or 1, seats only), reserved `u32` (20). A seat's
`index` is its `Seat` pose ordinal in the vehicle section. The game forms each resource id as `(handle << 24) | index`
with the row's kind; nothing is hashed. `registrar_create`, `registrar_seats`, `UcSeatSpec` and the legacy kinds are
unchanged.

**The 256-row bound** (register row, §14): one registration describes one ship; 256 covers the route's ships with room
(PR 1's archive test reports each route ship's seats, doors and lifts: the C2, the Golem, the Gladius), and it bounds
the call's work and allocation under the registrar's lock. **A ship needing more** is refused (`UC_INVALID`, naming
the count): the placement fails and nothing is registered; raising the bound is a register change, not a second call.

### 9.2 Content queries (`UC_CAP_CONTENT` = 4,194,304)

The content is immutable for the session; answers are copies with no tick.

| Slot | Contract |
| --- | --- |
| `content_count(session, kind u32, out *u32) → u32` | the number of items of a kind |
| `content_item(session, kind u32, index u32, out *UcContentItem) → u32` | one item; `UC_INVALID` out of range |
| `content_id(session, kind u32, index u32, bytes *u8, capacity u32, required *u32) → u32` | the item's id, UTF-8, no terminator; `*required` its length; `UC_TOO_SMALL` when `capacity` is short, writing only `*required` |

Kinds: vehicle 1, environment 2, pad 3 (PR 2, with WP-F7's content resources; `UC_UNSUPPORTED` before), destination 4,
body 5, seat 6, content frame 7. **No length limit**: any id the bundle admits is returned through `content_id`, so no
valid bundle becomes incompatible.

`UcContentItem` (120 bytes): `size u32` (0), `version u32` (4), `kind u32` (8), `index u32` (12), `frame u32` (16: the
binding frame of an environment, a destination's, a body's, a frame's own id), `owner u32` (20: a pad's environment
ordinal, a seat's vehicle ordinal, a frame's parent), `flags u32` (24: bit 0 a destination's `on_parent_surface`, bit 1
a seat's pilot flag, bit 2 a frame spins, bit 31 "seat flag known"), reserved `u32` (28), `resource u64` (32: a pad's
resource id), `value_mm [2] i64` (40: a body's reference radius and atmosphere height, floor mm), `translation [3] i128`
as `lo u64`, `hi i64` pairs (56: a frame's exact translation in its parent, s-units), `orientation [4] i32` (104: a
frame's static orientation at 2³⁰; a spinning frame's at tick 0). Every field is copied or exactly derived from
`uc_rules::Content`; the radius rounding is WP-F5 F5-2's.

### 9.3 Not added

No environment-sample or capability array (the HUD shows no gravity or density; under the reference model every ship
hovers). No change to `uc_read`'s tiers.

### 9.4 Negotiation and compatibility

- The game uses a feature only when the library advertises its bit **and** the negotiated table's `size` covers every
  slot of the feature. Otherwise it keeps legacy sessions and refuses bundle scenarios with "library too old".
- Tests: an old client (a table prefix without F9's slots, emulated through the internal size parameter as WP-F1's
  extension tests do) negotiates and runs unchanged on the new library; the new game against a table without them takes
  the legacy path; both merge-order outcomes of §Numbering compile-asserted by slot offset; each slot's invalid-argument
  cases (null pointers, wrong size or version, non-zero reserved fields, out-of-range kinds and indices, an index of
  2²⁴, 257 rows, a repeated `(kind, index)`, a second registration of one incarnation); and
  under a wrong FP mode, each slot returns `UC_BAD_FP_MODE` with guard bytes in every output untouched.

## 10. Interface contracts

### 10.1 What WP-F8 Part B gets from F9

| WP-F8 needs | F9 provides | Where |
| --- | --- | --- |
| The game's session loading the scenario bundle (PR 4) | §2, with the `actor` and `interior` sections once WP-F8 PR 1 writes them | PR 1 |
| Placed ships' identity under a requested id (PR 4) | §3: `FUCShipIdentity::Incarnation(placement)`, `PrimaryIncarnation()`, `OnStamped`, `OnGone` | PR 1 (RPC ships), PR 2 (pads) |
| Incarnation-keyed seat and flight-control resources, each seat's pose ordinal and pilot flag (PR 3) | §3.6, §9.1: a registrar handle per incarnation `h → (attachment, ship, generation)`, seat rows `(UC_SHIP_SEAT, index = pose ordinal, pilot)` with ids `(h << 24) \| index`, `ShipFlight(h)` for flight control; the pilot flag from the `interior` seat row when present, else the game's seat record matched by port path to the `Seat` pose id (Declared bridge, §15). WP-F8's test catalog is replaced by this shape; `UC_SEATING`'s seat `(ship, generation, pose)` is the handle's ship and generation and the row's pose | PR 1 |
| Reclamation of destroyed incarnations' leases within B4's caps (B4) | §3.6 retirement (immediate, everything under the handle released and removed) and detach cleanup; the caps and byte bound of §3.6; the hour-long churn test (§13 PR 1) | PR 1 |
| Exact receipts for door orders and lift calls (WP-F8 §7.3) | `FUCLaneQueue`: on a ship lane that also carries demands they are **reconciled** (matched from publications, else reconciliation with current state, as WP-F8 §7.3 allows); exclusive only where nothing else uses the lane | PR 1 |
| Walker presentation in the same space as ships (B5's driver) | `UCPresent`: the anchor, `ToWorld`, `PoseAt(entity, display time)` with §5's interpolation, crossing blends and lifetime breaks over the 64-tick history | PR 2, PR 3 |
| Every tick's publication handed to consumers | `UUCSimSubsystem::OnTick(const FUCSimTick&)` in order, before the presenter; `OnResync` | PR 2 |
| The observer in the game's session (B3, B5) | the 64-tick frame-link history and the scheduler's timeline | PR 2 |
| Presentation independence with identical commands (B5, r5-19) | §4.2's tick-addressed transport and §8's harness and negative controls; WP-F8 PR 4 adds walker intents and its tick-addressed grant transport | PR 2 |
| The driver's cost ≤ 1 ms p99 (B5) | §11's bridge series, per producer | PR 4 |
| Real-pack replay logs (r5-20) | `/sim/record`: bundle digest, rules identity, seed, every admitted caller command with its admission order and tick, the system commands' events and ticks, every tick's state hash; their replay path is WP-F7 B-2's | PR 1 (the facility; PR 2's independence test and PR 3's route use it) |

### 10.2 What WP-F7 Part B (and F11) get from F9

| WP-F7 needs | F9 provides | Where |
| --- | --- | --- |
| Pad grants keyed by the content resource id (§3.1, §21) | shared pad keys (`UC_PAD`, §3.6); `SCGrants::PadId` replaced in bundle sessions | PR 2 |
| Pad placements by `UC_PAD_SPAWN` under the grant (§7.3, §21) | §3.8 | PR 2 |
| Apertures posed through the game's door path (§14) | §5.5, `/sim/env_door` | PR 3 |
| The PIE half of the gate under origin following | §6.4: `ToWorld`/`ToCanonical`, single-environment loading | PR 3 |
| The in-game route (F11's driver) | `/sim` routes `ship/create`, `ship/destroy`, `ships`, `pad/claim`, `pad/release`, `pad/spawn`, `env_door`, `flight/intent`, `quantum`, `content`, `present`, and `record` (PR 1's facility); ids as decimal strings; rows as JSON. The driver replays WP-F7 §12.5's steps through §4.2, records the run with `/sim/record`, and compares receipts and hashes with `uc-bot`'s | PR 3 |
| The landing HUD, gear and door animation | §7, §5.5 | PR 3 |

### 10.3 What F9 needs from others

- **WP-F7 PR 2** for F9's PR 2 (pad spawn and grants, `UcPad`, `UcLanding`, `UcFrameAperture`, `UC_ENV_DOOR`, resource
  ids, `IN_PAD_VOLUME`).
- **WP-F8 PR 1** for world-less bundles and `interior` seat rows; **PR 2** for the migrated `phase1_route`.
- **The owner's answer to WP-F6 §16** for the trip's middle leg.

## 11. Measurement (PR 4)

### 11.1 Bridge cost ≤ 1 ms p99 (F0)

- **Counted:** every game-thread microsecond F9's session layer spends in the two hooks and its submissions: reads and
  decode, receipts and recovery, the ledger, the lane queue and its submits, the command builder, the presenter's
  history and §6.2's arithmetic, the HUD view-model refresh — N1's `Bridge` series extended, per producer.
- **Reported beside it:** the engine's transform propagation when actors move (`present_move`, as WP-N4's root move),
  thruster parameter updates, the sun's update, world shifts and re-poses with each hitch.
- **Where:** `phase1_route` in a standalone Development game, 1440p, §4.2's scripted trip segment (departure, a boost
  run, hard turns, a quantum leg, the Lorville approach), at least 10 minutes; PIE for information. **Gate:** ≤ 1 ms p99.

### 11.2 Frame time against the N4 control (F0: recorded)

WP-N4's method: each moving run between two **controls frozen at the same flight's poses** (A B A), outward views
included; `/sim/present freeze` holds the presenter at recorded poses while the session runs. Reported: wall, game,
render and GPU p99 for the Green Glade departure (space) and the Lorville approach over the terrain, the Δ beside N4's
+20.1–22.1 % (terrain) and +7.7 % (space). Recorded, not gated; worse than N4's is investigated before PR 4 merges.

### 11.3 Latency (live input only)

The scripted transport (§4.2) submits 60 ticks ahead by design, so it measures nothing about control latency. Latency is
measured on **live** demands (§4.1), driven by a device-level injector (`/sim/flight/input`: it sets the sampled input
state frame by frame, as a device would, and goes through §4.1 unchanged):
- **from** the demand's real sample time (`sample_ns`, the frame's input sample on the session clock) **to** the end of
  the first rendered frame whose presented state includes the tick that applied it (the first frame whose display time,
  sample time − `D`, has reached that tick's deadline, or that extrapolates into it when `D` = 0). `D` is already inside
  this interval and is **not** added again;
- broken down into sample → admission → applying tick's deadline → publication → latch → frame end (N1's series);
- p50 and p99 per variant (§12). The scripted runs' lead is reported separately, as the transport's setting, never as
  latency.

## 12. The flight-feel session at 60 Hz (PR 4; owner)

The register row reads "60 Hz tick … **adopt** … flight feel checked in Phase 1", and F0 makes the adoption conditional
on that check. F9 runs the check and records the owner's assessment; it does not infer a cause the experiment cannot
isolate.

### 12.1 Setup

- **Ships:** the Golem (the migrated `phase1_route`) and the Gladius (a new scenario `feel_gladius`: the Gladius on a
  usable pad of the Lorville XL top hangar, chosen by its landing-area GUID in the definition; and `feel_golem`, the same
  with the Golem, for gravity). Where it runs is owner question 2.
- **Manoeuvres** (F0): **hover** in Hurston's gravity above the pad and over the terrain mesh; **slow docking** in
  precision mode onto a pad, creeping the last metres from a few mm/s to 1 m/s; **boost** (a straight run and a boosted
  turn); **a hard turn** (full pitch and yaw, SCM and boost), in vacuum at Green Glade and in Hurston's atmosphere.
- **Presentation variants**, switched by the operator, unnamed to the owner while flying: `D` = 1 tick (default), `D` =
  2, `D` = 0 with extrapolation. They vary presentation latency and smoothness only; the simulation, its tick rate and
  command processing are the same in all.
- **Recorded:** the command logs and hashes (`/sim/record`), §11's series and latency, the owner's verdict per manoeuvre
  and variant, in the owner's words.

### 12.2 The scripted baseline

The same manoeuvres run scripted through §4.2 on both ships first, so the session's numbers have a repeatable baseline.

### 12.3 Recording the outcome

None of the variants changes the simulation's tick rate, so **no outcome of this session attributes feel to the tick
rate**, and no automatic disposition follows from it.

| Owner's assessment | Register row "60 Hz tick" (`docs/04-persistent-universe.md` §4) | F0 |
| --- | --- | --- |
| Acceptable at the default | **adopt**, "flight feel at 60 Hz assessed acceptable by the owner on the Golem and the Gladius (WP-F9, date)" | the 60 Hz condition met |
| Acceptable only with another variant | **adopt**, with the variant as F9's default (a §14 row change), and the assessment recorded | met |
| Not acceptable, or inconclusive | **open**, with the assessment recorded; it stays open until a controlled experiment that varies the tick rate itself, or an explicit owner decision (for example: attribute it to the reference model and leave it to the D21 harness; build non-canonical local prediction; re-register the tick, which re-registers the motion lattice and the corpus) | the condition stays open |

The owner decides; F9 supplies the record.

## 13. Tests and exit checks

Build: `cargo test --locked` on the changed crates with no warnings; the editor build of `UnrealCitizenEditor`;
`scripts/check_determinism.ps1` equal on both targets (unchanged rules; the arbitration corpus byte-identical; new
incarnation corpus files); `UnrealCitizen.Sim`, `UnrealCitizen.Grants`, the grant PIE tests, the scenario tests and the
contact gate green. Each PR's exit uses only that PR's and earlier code; deferred items are named.

### PR 1 — session content and identity (pre-F7)

- **`ucsim` / `uc-rules`:** layout asserts for `UcShipResource` and `UcContentItem`; handles allocated from 1, never
  reissued across retire, detach and re-attach, refused at 2⁴⁰ − 1 (the counter forced there); ids `(h << 24) | index`
  round-trip and are disjoint from every legacy kind; registration atomicity, the 256-row bound (256 accepted, 257
  refused), repeated `(kind, index)` refused, one handle per incarnation; strict actors: legacy `UC_SEAT`/`UC_LIFT`
  refused, an unknown handle, a foreign attachment's handle and a retired handle denied, shared `UC_DOOR`, pad and Garage
  keys unchanged; **retirement** of a handle with nothing held, with a seat held (the holder's pose walking with its
  epoch advanced, `ShipFlight(h)` released, every row and lease of `h` gone, the holder's later release "not granted"
  with a walking pose), and after the seat's lease **expired** (released by expiry with its metadata present; retirement
  finds nothing held); a claim admitted before retirement and decided after it denied; **detach** retiring every handle
  of a strict attachment (a held ship seat released, the actor's pose walking, a held pad kept fenced), and a poisoned
  registrar making detach report `UC_POISONED`; legacy actors and the arbitration corpus byte-identical; §9's common
  rules and §9.4's compatibility, invalid-argument, guard-byte and FP-mode cases; content queries for kinds 1, 2, 4–7
  against `uc_rules::Content` on the `phase1_route` bundle (ignored, archive) and a synthetic bundle, including an id
  longer than 4 KiB through `content_id` (a sizing call, then the full id); the archive test reporting the route ships'
  seat, door and lift counts against the 256-row bound.
- **Trusted pilot input across re-creation** (`ucsim`, bound offline sessions with the test registrar): ship X at
  generation 1 handed between two actors three times (its `ShipFlight(h₁)` epoch at 6), destroyed with **an old
  transition still queued** and **the old lease still held**; X re-created at generation 2 and registered (`h₂`); its
  pilot seat claimed by a third actor: `ShipFlight(h₂)` at epoch 1 and `UC_PILOT (X, 2)` applied at the next tick (no
  floor from `h₁`); the queued generation-1 transition executes `STALE` and does not suppress it; then `h₁` retired and
  a delayed claim on its seat denied. The same sequence on a legacy (unregistered) ship gives exactly the `0616667`
  outcomes (floor and per-id coalescing unchanged).
- **New arbitration corpus** (`arbitration-incarnation*.json`, Windows and Linux): two attachments registering the same
  `(X, 1)` and racing their own pilot seats (both granted: different handles); a retired handle's delayed claim, write
  and release; a held seat retired; a strict attachment detached with seats held and a pad held.
- **The hour of churn** (a `ucsim` test under the counting allocator, coordinated with WP-F8 B4's hour proof; 216,000
  ticks): two strict attachments; each creates, registers, uses and retires a ship incarnation every 300 ticks (720 per
  attachment), with its pilot seat claimed and renewed, a door set, a lift claimed, and at every third retirement the
  seat **left held**; after every retirement, delayed operations on the old handle (claim, set, use, renew, release),
  all denied; one attachment detached with seats held and re-attached every 36,000 ticks. Asserted at **every tick**:
  live handles, ship resource rows and leases within §3.6's caps; after every retirement and every detach the counts
  back at their baseline; requested bytes, retained and peak, within §3.6's bound plus WP-F8 B4's lease bound; no
  growth between the first and the last 10 minutes.
- **Game automation** (`UnrealCitizen.Sim.Identity.*`, `phase1_route` bundle, Golems by `/sim/ship/create` in Green
  Glade's exterior frame at test poses):
  - **placed with an identity**: matched `APPLIED`, stamped `(id, 1)`, registered (handle), its pilot seat claimed
    through the registrar, `UC_PILOT` applied in the session;
  - **a failed placement**: the actor's level load forced to fail after `APPLIED` → torn down, tombstoned, retired; and a
    create refused by the rules (an invalid vehicle ordinal, WP-F1 §1) → no actor, nothing destroyed;
  - **a denied destroy and its retry**: a body reframed into the ship's frame → `DENIED`; the body leaves → the retry
    `APPLIED`, no timer;
  - **a lost receipt**: the latch's reads skipped for more than `UC_HISTORY_CAPACITY` ticks (a test hook) across the
    receipt's tick, so the next read is `UC_RESYNC`: an `APPLIED` create recovered from `uc_lane_receipt` and stamped;
    a create `DENIED` for a live id (made live by the test hook outside the reservation) recovered as denied and **not**
    taken as success although the id is visible;
  - **an unknown outcome with a pre-existing live id**: id X live from a placement the test hook created on its own
    path; a create of X injected with its lane receipt forced to another request's (the invariant broken by the hook) →
    `UCSIM_IDENTITY_INVARIANT`, **no destroy submitted** (the audit log shows none), the session closed fail-closed
    (grants denying, the scenario offering a restart), and after the close no entity live; and the reservation refusing
    a second placement of a reserved id before submission;
  - **re-creation while a seat and a door are held**: the pilot seat and a door write held on `(X, 1)`; teardown
    releases them; `(X, 2)` created and registered; delayed old-incarnation operations injected after the re-creation —
    a seat claim and a door write on the old handle (denied: no such handle), a demand with the old pilot epoch
    (`STALE`), a destroy naming generation 1 (`STALE`), a quantum order with the old epoch (`STALE`) — and `(X, 2)`'s
    seat, door (at its authored rest) and pilot unaffected; again with the old seat **still held** at the destroy
    (retirement releases it; the same actor claims `(X, 2)`'s seat at once);
  - **restart**: `/sim/restart` with `(X, 1)`'s seat held: the close detaches and releases it; the new session creates
    `(X, 1)` again under a new handle; the same actor's seat claim granted at once; an old-handle claim and write from
    the game's stale cache denied; and with the old seat's lease expired before the close (a stall past the TTL), the
    same outcome;
  - **overlapping sessions**: two PIE clients each place `(X, 1)`; each claims its own pilot seat (both granted); one
    retires its incarnation while the other's seat stays held and usable; an environment door (shared) still races to
    one winner across the two;
  - **lanes**: an exclusive create outstanding while nothing else is submitted on its lane; a reconciled quantum order
    at `k`, a demand at `k` and another order at `k + 1` admitted together and each receipt matched; a reconciled
    order's receipt lost across a resync reported "outcome unknown" and reconciled from `UcQuantum`; a partial submit
    keeping order; the audit reporting zero bypasses;
  - the session swap at scenario start, and a terminal session error failing grants closed.
- **`/sim/record`**: a recorded run's admitted caller commands, their order and ticks, the system commands' events and
  every tick's hash, round-tripped through its file format.
- **Bundle:** a wrong digest, a missing file and a missing required section each refuse the scenario by code; the load
  off the game thread (its longest game-thread frame reported); private bytes with one and two PIE clients reported.
- **Deferred to PR 2:** pad kind 3, every `UC_PAD_SPAWN` and pad-grant test, `IN_PAD_VOLUME` on creates, scenario and
  Garage placements.

### PR 2 — placement, input, presentation

- **Placement:** the migrated `phase1_route` Golem spawned by `UC_PAD_SPAWN` on Green Glade's pad under its grant,
  stamped, `UcLanding` landed and cleared; a stale `pad_epoch` (`NOT_HELD`) failing the placement; an ad hoc create
  inside a pad volume (`IN_PAD_VOLUME`) failing; repeated classes (two C2 placements) with distinct ids, both spawned;
  the Garage retrieving and storing a fleet ship, its occupant from `UcPad`, and refusing the pilot placement's fleet
  ship while it is out; `c2_hangar`'s C2 by the world-less rule once WP-F8 PR 1 gives it a bundle (else deferred, named
  in the PR); `player.vehicle_pad`; two usable pads without it refused by name; PR 1's identity cases re-run on the pad
  path.
- **Live input policy:** at 60, 30, 20 and 8 fps (frame pacing forced): one demand per frame that advanced the target,
  at most one per tick, never lapsing between frames; a 250 ms stall lapsing it and the braking visible in the
  actuation; refused when not seated or without the grant; precision 1 mm/s arriving as 60,000 v-units; every quantum
  order and refusal name; a landing request and a hangar door order.
- **Scripted transport:** a run with a stall shorter than the lead identical to one without; a stall longer than the
  lead failing the run as `UC_LATE`; a quantum order at `k`, a demand at `k` and another order at `k + 1` on one ship
  lane, all admitted with the full lead, every receipt matched.
- **Presentation:** §6.2's oracle tests; the presenter against recorded streams for straight flight, a hard turn, a
  spinning frame, a resync, a lifetime break (no interpolated point between the two incarnations), extrapolation stopping
  after 2 ticks; **crossings** (§5.3), each in an offline white-box session that exposes the rules' end-of-tick
  old-frame position: the Hurston grid crossing and F6's arrival crossing, each **with a stationary witness** (a body
  crossing at 1 mm/s with no rotation), **with large linear velocity** (200 m/s and 1,500 m/s) and **with angular
  velocity and Hurston's spin**: the tick instants presented exactly; the same-instant carry error (the oracle's old-
  versus new-frame conversion at tick `k`) within the link's bound; the presented crossing chord within that bound of
  the old frame's chord at every display time; no snap; `present_crossing` logged.
- **Live latency series** (§11.3) produced by `/sim/flight/input` and checked against a synthetic step input: the
  measured interval includes `D` once.
- **Thrusters:** on the C2 and the Golem every main thruster's `d` within 10° of +X and every retro's of −X; a pure +X
  demand lights mains only, a pure yaw only emitters with a yaw lever of that sign; a hold in gravity shows the
  compensating thrust.
- **The seam's exit with the substitute model** (WP-F4 §1): the game library runs the reference model only, so a
  publication stream recorded from an offline `ucsim` session under `Substitute` is fed to the presenter and the thruster
  mapping; their outputs depend only on published motion and actuation. The HUD view model's half is PR 3's.
- **Independence and negative controls:** §8's four runs equal; the leak detected; the raw submit detected.

### PR 3 — origin following, environments, HUD

- **Anchor:** the Golem's trip segment by §4.2: the anchor changes exactly at committed frame changes; rebases every 10
  km; the camera's path continuous within 1 µm across every rebase and anchor change (a crossing tick's chord, §5.3,
  being ordinary motion); each hitch reported.
- **Environments:** every pad of every environment presented within 2 cm and 0.1° of `ToWorld` of its canonical pose
  with the anchor at the station, at L1 and at Lorville; WP-F10's gateway witness; the terrain level's centre vertex
  within 2 cm.
- **Cross-subtree placement** (§6.2): sibling frames 1 km apart under ancestors rotated by large angles and translated
  by 2⁸⁰ s-units, and the route's real siblings (Green Glade's exterior and its large hangar, with the anchor in each),
  against an independent 256-bit oracle within §6.2's bound and within the 2 cm target.
- **Moving relative frames:** a synthetic world in which a body-fixed site lies 50 km from an anchor outside the body's
  grid: over 600 ticks of spin the level stays hidden and counted; with the body not spinning it is shown and stays
  within 2 cm of its canonical pose over the same ticks; the sun's orientation against the star frame each tick.
- **The contact gate** on `c2_hangar` and `phase1_route -Environment 0` through `ToWorld`, zero disagreements, with the
  anchor deliberately 100 km away.
- **HUD:** view-model tests from recorded rows (every quantum flag word, every refusal name, a lapsed demand, the altitude
  within 1 mm of F5-2's radius), and the substitute-model stream through the HUD view model.
- **Routes:** each `/sim` route of §10.2, with a high-bit id round-tripped.

### PR 4 — F0's check

- **The trip flyable in PIE:** `phase1_route` from the prepared start through pad grant, spawn, seat, lift-off,
  departure, quantum, the middle leg per the owner's WP-F6 §16 answer, Lorville's pad grant, hangar door and touchdown
  (`UC_LANDED`, cleared), by §4.2's scripted pilot; the owner may fly it in the session. Receipts and hashes recorded.
- **Bridge ≤ 1 ms p99**, frame time against the N4 control, latency (§11).
- **The flight-feel session** recorded, and the register row set by §12.3.
- **Identity** re-run on the pad path: the Golem on Green Glade's pad re-created while its seat and a door are held.

## 14. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
| --- | --- | --- |
| Incarnation handles | a registrar-allocated handle per registered incarnation `h → (attachment, ship, generation)`, from 1, never reissued per registrar, refused at 2⁴⁰ − 1; resources `UC_SHIP_SEAT`/`DOOR`/`LIFT` with ids `(h << 24) \| index`, `index < 2²⁴`; flight control `ShipFlight(h)`, no pilot floor, pending transitions coalesced by `(ship, generation)`; strict actors; retirement releases and removes everything under `h` at once; detach retires a strict attachment's handles; pads, Garage records and environment doors shared; legacy sessions and corpus unchanged | **Declared** (WP-F9 §3.6; the requirement is WP-F1 §6's) |
| Incarnation caps | 65,536 live handles and 65,536 ship resource rows per registrar (inside WP-F8 B4's seat-catalog and lease caps), 256 rows per handle; 48 and 24 bytes per entry; beyond a cap `UC_FULL` and a failed placement | **Declared** (WP-F9 §3.6, §9.1) |
| Registrar resource kinds | `UC_SHIP_SEAT` 9, `UC_SHIP_DOOR` 10, `UC_SHIP_LIFT` 11 (first-merge rule) | **Declared** (WP-F9 §Numbering) |
| Pad grant key | WP-F7's content resource id, replacing `PadId(environment, bay)` | **adopt** (WP-F7 §3.1) |
| Requested ids | the player's fleet ship `FleetShipId("you", class)`; other placements `Id("placement", "<scenario>/<placement id>")`; ad hoc 64 CSPRNG bits, at most 4 draws; reserved across producers | **Declared** (WP-F9 §3.1) |
| Unknown create outcomes | impossible in a working session; a broken invariant or a terminal error closes the session fail-closed, never destroying on a baseline | **Declared** (WP-F9 §3.4; meets WP-F1 §6) |
| Lane classes | exclusive (create, pad spawn, destroy), reconciled (quantum, reframe, env door, WP-F8's door and lift orders), latched (demand, walk) | **Declared** (WP-F9 §3.2) |
| Placement facing | 0 | **Declared** (WP-F9 §3.8) |
| Session seed | `toy_config.seed` | **Declared** (WP-F9 §2.2) |
| Demand cadence and hold | one per frame that advances the target tick, at most one per tick; hold `clamp(2 × ticks per frame, 6, 30)` | **Declared** (WP-F9 §4.1; WP-F4 §3) |
| Precision full scale | 1,000 mm/s at full deflection | **Declared**, owner-tunable (WP-F9 §4.1) |
| Scripted transport lead | 60 ticks; a late command fails the run (a comparison input) | **Declared** (WP-F9 §4.2) |
| Display delay and extrapolation | ticks at the scheduler's deadlines; display at sample time minus 1 tick; extrapolation at most 2 ticks | **Declared**, recorded with the flight-feel session (WP-F9 §5.2, §12) |
| Reframe presentation | tick instants exact; the crossing tick blended like any other, its carry error bounded by the links' bound, not measured in the game | **Declared** (WP-F9 §5.3) |
| Presentation history | 64 ticks | **Declared** (WP-F9 §5.1; WP-F8 B3) |
| Anchor rule and arithmetic | the player's nearest content frame; offset in whole metres; the rules' row-5 matrices and row-9 up-carry with the offset removed exactly before conversion; outside the anchor's subtree, both sides up-carried to the common ancestor, cancelled exactly, the difference rotated down by the transposes | **Declared** (WP-F9 §6.1–§6.2) |
| Rebase radius | 10 km | **Declared** (WP-F9 §6.3) |
| Level visibility | 200 km; levels on moving relative frames hidden | **Declared** (WP-F9 §6.4) |
| Thruster mapping | direction from the mount's plume, lever from the pivot, strength from the applied actuation | **Declared** (WP-F9 §5.4) |
| Bridge cost | ≤ 1 ms p99 on the game thread over §11.1's run | **adopt** (WP-N1 Scheduling gate); re-measured with flight |
| 60 Hz tick (PR 4) | the owner's assessment per §12.3 | **adopt** confirmed, or **open** |

F9 copies no Orrery code or constant. F9 adds **no rounding row** to the rules: the presenter reproduces WP-F4 rows 5 and
9 (§6.2), its downward rotation of a cancelled difference rounds half away per link (presentation, not canonical), and
the content answers reuse WP-F5 F5-2; handles and resource ids are exact; binary64 enters only after the exact part.

## 15. What stays Declared

| Item | § | Trigger | Consequence | Test |
| --- | --- | --- | --- | --- |
| Seed = `toy_config.seed` | 2.2 | a rule that draws randomness on the route | every session of a build draws the same stream | logged; replay uses it |
| Ad hoc ids random, 4 draws | 3.1 | a fourth collision | the placement fails with a message | forced collision |
| Fail closed on a broken identity invariant | 3.4 | a lane receipt of another request, or `UC_NO_DATA` after the target (only by a defect) | the session closes and the scenario must restart | §13 PR 1 |
| Reconciled orders | 3.2 | an order's receipt lost across a resync | "outcome unknown"; the state rows decide; no automatic resubmission | §13 PR 1 |
| Per-session ship resources | 3.6 | two PIE clients placing the same fleet ship | each has its own seats and flight control; Phase 2 shares them | overlapping-sessions test |
| Retirement releases held ship leases at once | 3.6 | a ship torn down with its seat still held, or a session closed | the holder stands at once; its own later release is "not granted" with a walking pose | §13 PR 1 |
| Poisoned registrar fails the instance closed | 3.6 | a panic inside the registrar | no replacement session on that registrar until it is recreated | §13 PR 1 |
| 256 rows per handle | 9.1 | a ship with more seats, doors and lifts | its placement fails by name | §13 PR 1 |
| Facing 0 | 3.8 | a pad whose approach needs the other facing | the ship stands reversed | spawn test |
| World-less primary vehicle | 3.8 | several usable pads and no `vehicle_pad` | refused by name | §13 PR 2 |
| Pilot flag from the game's seat record until WP-F8 PR 1 | 10.1 | a seat whose port path matches no `Seat` pose | no row for that seat; reported | catalog test |
| Adaptive hold | 4.1 | a stall longer than the hold | the ship brakes for the rest of the stall | stall test |
| Precision 1 m/s | 4.1 | the owner's docking preference | finer or coarser docking control | 1 mm/s test |
| Scripted lead 60 ticks | 4.2 | a stall longer than 1 s in a scripted run | the run fails and is repeated | lead tests |
| `D` = 1, `E` = 2 | 5.2 | the session | 16.7 ms latency against extrapolation's corrections | §12 |
| Crossing blend | 5.3 | every crossing | the carry error (≈ 2.8 mm at most at Hurston) spread over one tick's chord, not shown or measured apart | crossing tests |
| Anchor = nearest content frame | 6.1 | an anchor change with rotated axes | a level re-pose hitch | §11 |
| Rebase 10 km | 6.3 | always | sub-millimetre single precision for engine parts that are not large-world aware | §13 PR 3 |
| Visibility 200 km; moving-frame levels hidden | 6.4 | a site visible from farther, or a site on a moving relative frame within reach | it pops in at 200 km, or is not shown | §13 PR 3 |
| The sun from the star frame, made movable | 6.5 | a level whose directional light is not a sun | that light turns anyway; a movable light costs more | §11 |
| Thruster direction and lever | 5.4 | a plume not along its thrust; an off-pivot centre of mass | the wrong emitter lights | thruster test |

## 16. Contracts this package amends, per PR

| PR | Document | Change |
| --- | --- | --- |
| 1 | `WP-F0-phase1-plan.md` row F9 | scope adds `crates/ucsim` (registrar, session, host, slots), `uc-rules/src/grants.rs` (handles, ship kinds, strict actors, retirement, detach cleanup) and `game/…/Private/Sim/` (one session, ledger, queue, record) beside `Private/Flight/`; F9 PR 2 needs F7 PR 2; WP-F8 PR 1–2 for world-less bundles and the migrated route. The exit wording is unchanged (§3.4 meets WP-F1 §6 as written) |
| 1 | `docs/04-persistent-universe.md` §3 | one bound session per game instance; the two capabilities, five slots, three resource kinds and two records with the merge-order rule; §14's PR 1 rows |
| 1 | `WP-F4-flight-rules.md` §3 ("Trusted input") | for registered ships the session reads `ShipFlight(h)` with no floor and coalesces by `(ship, generation)`; legacy ships unchanged |
| 1 | `WP-N5-fenced-grants.md` "Persistent keys", N5a contract | incarnation handles and ship kinds in bundle sessions, strict actors, retirement and detach cleanup for strict actors; legacy sessions unchanged |
| 1 | `WP-F1-entity-registry.md` §6 | the identity items marked done with RPC-created ships; "one outstanding request per lane" applied to the identity requests (exclusive class), the other orders reconciled (§3.2) |
| 1 | `WP-F10-scenario.md` §3, §4 | the bundle staged for packaged builds; the record-only startup keeps the bundle |
| 2 | `WP-F1-entity-registry.md` §6 | the placement items (scenario, Garage) marked done |
| 2 | `WP-N5-fenced-grants.md` key table | the pad key is WP-F7's resource id |
| 2 | `WP-F10-scenario.md` §2 | optional `player.vehicle_pad` |
| 2 | `WP-M4-thruster-vfx.md` | thrusters driven from the actuation summary while a driver owns the ship |
| 2 | `docs/04-persistent-universe.md` §4 | §14's PR 2 rows |
| 3 | `WP-F10-scenario.md` §6, `scripts/contact_gate.ps1` | the gate and the gateway witness through `UCPresent::ToWorld` |
| 3 | `docs/04-persistent-universe.md` §4 | §14's PR 3 rows |
| 4 | `docs/04-persistent-universe.md` §4, `WP-F0-phase1-plan.md` | the 60 Hz row per §12.3 |

## 17. Owner questions

1. **Input bindings and devices.** Is the mouse a virtual joystick (offset → rate) or relative (delta → rate)? Which keys
   for strafe, vertical, roll, boost, precision, quantum, landing request and hangar door; a gamepad or HOTAS in Phase 1?
   *Recommendation:* mouse as virtual joystick for pitch and yaw, WASD strafe and throttle, Space/Ctrl vertical, Q/E
   roll, Shift boost, a precision toggle, B for the quantum panel, N for landing request; gamepad later.
2. **The flight-feel session.** When, and where (Lorville for gravity and atmosphere, Green Glade for vacuum), cockpit
   or a chase camera too? *Recommendation:* both places, cockpit first, variants unnamed, the Golem then the Gladius.
3. **Latency over smoothness.** If the default's 16.7 ms display delay is felt, may the default become extrapolation?
   *Recommendation:* decide from the session (§12.3 row 2).
4. **The HUD.** Content as §7 and a minimal layout for Phase 1? *Recommendation:* yes, reviewed in the session.

No other decision is needed: §15's items are presentation and identity choices the data cannot make, and none changes a
rules outcome.

## 18. Out of scope

- Quantum travel effects and the quantum section's `VFX*` / `ShaderNode*` velocities (WP-F6 §17), Mach cones, vapour
  trails, camera effects, flight sound.
- Hurston beyond the terrain patch, atmosphere rendering, the star's disc; levels on moving relative frames (hidden).
- Walking presentation, the observer and the sample stream (WP-F8 Part B); door and lift presentation under the walker
  driver.
- Other actors' ships and avatars (Phase 2); shared incarnations across sessions (WP-F8's Phase 2 follow-up).
- Non-canonical local prediction of the own ship; a tick-rate experiment (both only if the owner decides, §12.3).
- Streaming environments in and out by distance; gear retraction; the Garage's elevators; packaging (on request only).

## Design review

| Round | Reviewer | Findings | Outcome |
| --- | --- | --- | --- |
| 1 | Terra (`out/review/f9-brief-terra1.md`) | 13 (6 P1, 7 P2); verdict revise | Revised (r2), each finding checked against the code at `0616667` and answered by a design change. **1** incarnation keys now include the registrar's **attachment serial** (minted at attach, never reused per registrar), so a restarted session's `(X, 1)` and a concurrent PIE session's `(X, 1)` have different keys; registration, strict actors and retirement are scoped to the caller's attachment (one session cannot retire another's); shared races stay explicit (pads, Garage records, environment doors, legacy sessions); restart, overlapping-session and delayed-operation tests (§3.6, §13 PR 1). **2** confirmed: `Grants::release` (and expiry through it), `renew` and `record` index `self.seats[&id]`; retirement now denies new claims at once but keeps the seat metadata until the release or expiry has cleared the pose and flight control; tests for release and for expiry (§3.6). **3** ids reserved across all producers; ownership only from a matched receipt; an unknown outcome is `Unresolved`, kept reserved and never destroyed; a test with a pre-existing live id (§3.1, §3.4). **4** PR 1 made independent of WP-F7: its pre-F7 contract (only RPC ships get identity, no pad kind, no pad ids or `IN_PAD_VOLUME`), the pad kind and every pad test moved to PR 2 (Deliverables, §9.2, §13). **5** the deterministic tick-addressed scripted transport (lead, batch order, `sample_ns` 0, grants outside the window, stalls) separated from the live sampling policy, which is tested on its own at 60–8 fps with an adaptive hold (§4.1, §4.2). **6** §6.2 specifies the arithmetic: the rules' row-5 matrices in 128-bit integers, the row-9 up-carry innermost first in 256-bit, the whole-metre offset subtracted exactly before any binary64; a canonical reframe's carry error is shown as a declared, logged snap; tests against 256-bit oracles at large rotated offsets and at the Hurston and arrival crossings (§5.3, §6.2). **7** levels whose transform relative to the anchor changes with time are hidden and counted (none on the route), constant ones posed per anchor change, the sun updated per frame as a movable light; a synthetic test (§6.4, §6.5). **8** only the player's fleet ship uses `FleetShipId`; other placements get stable per-placement ids; Garage conflicts refused through the reservation; repeated-class and Garage tests (§3.1). **9** WP-F7's merge-order rule: fixed bits, slots and record versions allocated at first merge with both outcomes stated; callers check capability and table size; common validation and the FP-mode no-output rule for every slot; old/new client tests (§Numbering, §9). **10** ids through a sized `content_id` copy; no new admission limit (§9.2). **11** the 30 Hz variant removed; the owner's assessment recorded; no attribution to the tick rate; inconclusive stays open until a controlled experiment or an owner decision (§12). **12** PR boundaries: the HUD's substitute-model half in PR 3, F1 §6 marked done per PR, deferred items named (§13, §16). **13** the lane queue is the only submission path (session submit private), typed canonical provenance, a run-time audit of command events, and two negative controls (§8) |
| 2 | Terra (`out/review/f9-brief-terra2.md`) | 11 (4 P1, 6 P2, 1 P3); verdict revise | Revised (r3), each finding checked against the code at `0616667` (`session.rs:52–74`, `host.rs:293–299`, `grants.rs:232`, `registrar.rs:250–257`) and answered by a simplification. **6** (taken first) the truncated hash replaced by a **registrar-allocated incarnation handle** (a counter from 1, never reissued) with new resource kinds `UC_SHIP_SEAT`/`DOOR`/`LIFT` and ids `(h << 24) \| index`: a bijection in its own namespace, so no collision policy is needed (§3.6, §9.1). **1** registered ships use `ShipFlight(h)` with no pilot floor (a new handle starts at epoch 0) and coalesce pending transitions by `(ship, generation)`, an old generation's executing `STALE`; legacy ships unchanged; a test with three old-key handoffs, a queued old transition and the old lease held (§3.6, §13 PR 1). **2** `Registrar::detach` now retires every handle of a strict attachment, releasing held ship seats (pose walking) and their flight control; busy (blocking lock, never `UC_BUSY`), failed (poisoned registrar: the instance fails closed) and expiry-first outcomes defined; restart tested after release and after expiry (§3.6). **4** retirement now releases everything held under the handle and removes it at once, so only live handles hold memory; delayed operations fail on a handle that no longer exists and is never reissued; caps (65,536 handles, 65,536 rows inside WP-F8 B4's, 256 per handle) and a 4.5 MiB byte bound; the hour-long same-session churn test with row and byte counts at every tick (§3.6, §13 PR 1). **3** the ABI has one lane per ship, so lanes carry three classes: exclusive identity requests (create, pad spawn, destroy: exact `uc_lane_receipt` recovery), reconciled orders (quantum, reframe, doors, lifts: matched from publications, else reconciled from state, as WP-F8 §7.3 allows) and latched demands; the scripted stream interleaves orders and demands with the full lead, identity requests outside the window; tested (§3.2, §4.2). **5** WP-F1 §6 is met as written: in a working session an exclusive request past its target always has its own lane receipt, so an unknown outcome is a broken invariant or a terminal error, and either closes the session fail-closed (nothing destroyed on a baseline, nothing left live); no amendment to F1 or F0; the pre-existing-live-id test kept (§3.4). **7** same-instant poses are only available to a white-box test: the game now blends the crossing tick like any other (tick instants exact), bounds the carry error by the links' bound without measuring it, and the test compares the rules' end-of-tick old-frame position with the published new-frame one at the same tick, with stationary, fast and rotating crossings (§5.3, §13 PR 2). **8** cross-subtree placement specified: both sides up-carried to the common ancestor with the rules' arithmetic, cancelled exactly, the difference rotated down by the transposed integer matrices; bound about 0.4 mm within 200 km; sibling tests against an oracle and the 2 cm target (§6.2, §13 PR 3). **9** `/sim/record` moved to PR 1, used by PR 2's independence test and PR 3's route (§10). **10** latency measured on live demands only (`/sim/flight/input`), from the real sample time to the end of the first frame showing the effect, `D` counted once, the scripted lead reported apart (§11.3). **11** `content_id`'s `UC_TOO_SMALL` and the zero-capacity sizing call made the explicit exception to "failure writes nothing", with guard-byte tests for every outcome; the 256-row bound registered, justified and a larger ship's placement refused by name (§9, §9.1, §14) |
