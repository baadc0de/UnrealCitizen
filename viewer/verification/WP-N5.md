# WP-N5 verification: fenced grants in Unreal (N5b)

Brief: [`docs/work-packages/WP-N5-fenced-grants.md`](../../docs/work-packages/WP-N5-fenced-grants.md), "N5b Unreal
contract". This is the **Authority** gate of `docs/04-persistent-universe.md` §6. The runs are from 2026-11-29 and -30 on the
development machine: Ryzen 9 9950X3D (32 threads) and RTX 4090, Windows 11. The editor is the SCViewer fork of UE 5.9
(`scviewer/5.9`), running the UnrealCitizen editor target. `ucsim.dll` is the release build from
`game/scripts/build_ucsim.ps1`. Its stamp reads
`rustc 1.100.0 x86_64-pc-windows-msvc release flags=-Ctarget-cpu=x86-64 features=none source=b778dd5`.
The registrar delay is one tick (`uc.Grants.DelayTicks`).

This record replaces the earlier ones after five reviews of PR #84: Codex Terra's two
(`out/review/n5b-terra.md`, `out/review/n5b-terra-r2.md`, both "do not merge") and Codex Astra's third to fifth
(`out/review/n5b-astra-r3.md`, `-r4.md`, both "merge after fixes", and the final check `-r5.md`). "Review fixes" and
rounds two to five answer each round's findings. The numbers below are from the runs after the round-five fix
(2026-11-30), unless a run is named otherwise:
- `out/n5b/r11-all`: the suite, twice (39 tests). Round four's runs: `out/n5b/r10-all` (38/38 twice, code at 28c8c96)
  and `out/n5b/r9-all` (before the door-id fix, 37/37 twice);
- `out/n5b/r11-scenario`: the scenario races and the cases of rounds two to five on the real C2. Round four's:
  `out/n5b/r10-scenario`, and `out/n5b/r9-scenario3` before the door-id fix (`r9-scenario1` and `r9-scenario2`
  stopped in the new poison block, on the test's own first-person setup, fixed);
- `out/n5b/r11-game` (round five) and `out/n5b/r10-viewer` (round four; round five changes only the game module, which
  the viewer does not load): the regressions (`out/n5b/r9-game` is the run that found the door ids);
- `out/n5b/r9-determinism.txt`: the corpus on Windows and Arch (no Rust change in round four);
- `out/n5b/garage-cmp-main` and `out/n5b/garage-cmp-branch`: the Garage floor retrieval on `main` and on the branch
  (round two).

## Verdict

| Gate item | Result |
| --- | --- |
| Exactly one winning grant per contested resource | **Pass.** Two PIE clients' arbiters raced a seat, a pad and a Garage retrieval in one frame: 6 claims, 3 granted, 3 denied, one winner each, in both suite runs. The real paths were raced in the prepared `c2_hangar` scenario, with both clients running it in one editor, each with one winner: the pilot seat (E pressed in both), the rear ramp (Ship Link), the C2's lift (call to the top deck), the C2's retrieval to the bay, and a C2 / Golem pad race. |
| An admission and exactly one terminal per request | **Pass.** Terminals are now counted by request id over the session's lifetime. Every admitted request was decided once (`granted + denied = admitted` for each client, asserted once nothing was queued or in flight) and none twice (0 duplicate terminals), with 0 busy, full or invalid. |
| A dropped acknowledgement and a retry return the same outcome without a second grant | **Pass.** A door's write (one atomic `UC_SET`) had its first admission dropped. The retry with the same id and payload returned the identical admission (`retried_same=1`), and the request has one terminal. An exact retry after the outcome returned the original admission and terminal. The door's epoch moved 0 → 1: one grant. |
| An old-epoch command after a handoff has no effect | **Pass.** After the seat handoff (A released at epoch 2, B claimed at 3), A's release, renewal and use under fence 1 were denied; B keeps the seat at epoch 3 with value 0, and flight control moved with it. An in-flight walking sample of the seated epoch was denied, a queued one dropped, and only the current-epoch sample (333 mm) applied. A claim granted while its client stalled past the TTL, then taken by the other client, is delivered as **superseded** and never acted on. A door write superseded by a later opposing write is delivered as superseded with the latest value. Round two: a door correction conditional on its write's terminal epoch loses to a later write (arbiter and the real C2 ramp), and a release with nothing held is never a success. |
| Both clients' UI and an observer agree | **Pass.** For each resource, both clients and an observer session on the same registrar saw the same holder and epoch. The losing client's Garage row reads "Out in another session" with `held_by`, and its prompt reads "Seat occupied". The losing client presented the winning ramp state and followed the holder's lift state. Round two: a follower acknowledges a lift revision only once applied, recovers from a blocked leg, and follows a new holder after the old one lost the lift mid-trip; both lifts end at the same stop in every case. Round three: the lift's door state is published and followed; a holder that loses the lift while its carriage moves sends nothing shared afterwards, and both carriages end at the new holder's stop with the same gate. |
| The arbitration corpus on Windows and Arch | **Pass.** `scripts/check_determinism.ps1` exits 0 on the rules digest of the first round's fixes (the lift kind and `Set`; round two changes no Rust): every ordered line is equal on `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu` (Arch, WSL2), ending `PASS 8 cases 22 ticks` (`out/n5b/r3-determinism.txt`, again in `out/n5b/r6-determinism.txt`). |
| Existing seat, door, lift and Garage automation | See "Single player and the viewer". |

## Review fixes, round five (Astra, `out/review/n5b-astra-r5.md`)

Astra's final check left one blocker, item 4: an uncached release that found the registrar busy was deferred as
(key, callback) with request id 0. The walking baseline had nothing to abandon, and if the same actor entered the seat
again before the deferred release was serviced, the latch installed the new hold first and the release took the new
hold's fence.
- **Fix.** A deferred release is bound to the occupancy it was asked for: the epoch of the last claim this actor was
  granted for the key (`UUCGrantSubsystem::ReleaseBound`). A cached hold under another epoch, or a registrar holder
  under another fence, is never released; the release is answered not granted. It carries a cancellation handle
  (`DeferredHandleBit`) that survives its retries and maps to its request once submitted. `Abandon` accepts the
  handle, and the seat's walking baseline retires it.
- **Test `Grants.PIE.DeferredRelease`.** A pad is claimed and released. A second, uncached release finds the registrar
  busy and is deferred. The same actor claims the pad again, and then the deferred release is serviced: it is not
  granted, and the later hold survives in the cache and in the registrar at its own epoch. A second deferred release,
  retired by its handle, is never serviced and its callback never runs.
- **Test (scenario, "Seats, round five").** Client 0 sits. Its cached hold is dropped and the registrar is busy, so
  its release is deferred. The lease expires, the walking baseline is accepted and retires the deferred release. It
  enters the same seat again, and only then are deferred releases serviced: still seated 3 s later, with the registrar
  showing the new hold under its own fence.
- **Item 5's remainder** is on the brief's deferred list: an already-admitted lift-generated door write commits against
  the door's epoch alone, and its callback can be abandoned on lift loss before it checks the lift fence.

## Review fixes, round four (Astra, `out/review/n5b-astra-r4.md`)

Astra's fourth round ("merge after fixes") found round three's blockers 2 and 7 resolved and the rest partly resolved,
and ten new blockers in the delta. Each is fixed as follows; where more event replay would have been needed, the fix
presents from the latest registrar state instead (the coordinator's convergence rule).

1. **A refused lock changes nothing.** A lock order granted by the registrar runs its access check before the lock
   changes (`ExecuteDoorOrder` with the granted lock). Refused, the door keeps its lock and the registrar is corrected
   back to the prior lock under the write's fence (`WriteAt(…, O.Epoch)`).
   - **Test (scenario, "Doors 4").** Client 0 orders the closed ramp locked and its owner changes before the grant:
     "Owner access required", the door never locked, the registrar back at (closed, unlocked) two epochs on (the write
     and its correction), one correction.
2. **The owner's cargo open is two bits.** The owner's open of a locked door for cargo is resolved as one transition
   (open and unlocked, `FDoorGrant::bCargoUnlock`) and written so; the relock afterwards is the door's own lock order
   (`RestoreCargoDoorLocks`).
   - **Test (scenario, "Doors 5").** During the cargo access the registrar holds (open, unlocked) and client 1 presents
     it; once the cargo has gone the door is relocked in the registrar and on client 1.
3. **Terminal failure, everything once.** `Latch` stages the decisions it reads. A terminal error later in the scan
   stops the scan; what was read is delivered as decided, then `FailSession` answers every queued, in-flight and
   deferred caller once with `bUnknown`. The ordinary `Close` drains the deferred releases too. On a live failure the
   denying arbiter is installed first, then every held grant's loss handler runs.
   - **Test `Grants.PIE.MidScanFailure`.** The first outcome read succeeds and the second is poisoned: the first claim
     is delivered granted once, the second unknown once, the held pad is lost with the session (`lost=1`), and a later
     claim is refused by the denying arbiter.
   - **Test (scenario, poison).** The client whose C2 the Garage placed on the bay seats its pilot; its session is
     poisoned. The pilot stands up, the seat's lease counts lost, and the world's arbiter is the denying one.
4. **A stalled release is retired.** Once a walking baseline is accepted, the old release is abandoned
   (`ISCArbiter::Abandon`: never sent if still queued, its callback never run if it is decided late), so it cannot act
   on a later claim of the seat.
   - **Test (scenario, "Seats, round four").** In this order: expiry, the walking baseline, re-entry into the same seat
     with the queue still held, then the queue resumes (the old release's delayed completion). The new claim is still
     held 3 s later, in the registrar too.
5. **Lift consequences carry their lift and fence.** Each lift-generated door order carries its lift and the lift's
   fence (`FDoorGrant::Lift`, `LiftFence`) and a stable order id (`OrderId`) that survives a correction: only the
   order with that id is completed by its outcome. Lift authority is read from the registrar at issue and at grant
   (`LiftAuthorityNow`: holder, fence, unexpired), never from the cached hold. Without it, the order is dropped before
   it is written ("Lift control ended") or put back after (corrected to the snapshot). Orders coalesce only with the
   same lift and fence.
6. **Followers present the published state.** A follower at rest at the published stop presents the published door
   state at every watch, whatever the revision (`LIFT_DOORS_FOLLOW`). Ordinary shared doors are presented from the
   registrar whenever they show anything else (the door watch is state-driven; see the contract).
   - **Test (scenario, "Lifts 2b").** Client 1's watch is paused while client 0 rides to the other deck and closes its
     doors there. Client 1 follows one leg behind; its own arrival opens its doors, and the next watch closes them, as
     published.
7. **Unwritten doors start at their authored state.** A door the registrar has no value for is at `bStartsOpen`.
   - **Test `Grants.UnwrittenRest`.** A first lock of a door that starts open writes (open, locked).
8. **Fleet identity goes with the load request.** The scenario and the Garage pass the fleet identity into the one
   vehicle-load request they make (`LoadPreparedEntity`, `LoadGarageVehicle`). The actor that request assigns is
   stamped from it (`StampLoadShipIdentity`), and `FinishLoad` drops it. Nothing is installed before the environment
   loads.
   - **Test (scenario, identity).** A fleet load that fails before it starts leaves no identity; the ordinary load that
     follows is local, with the immediate arbiter.
9. **Teardown after a dropped acknowledgement.** An abandoned request is discarded only if it was never submitted. One
   whose acknowledgement is pending is retried; a claim it grants is released at once.
   - **Test `Grants.PIE.AckPendingTeardown`.** The claim's acknowledgement is dropped and its owner goes: the same
     request is retried (`retried_same=1`), granted and released (epoch 2, free), and its callback never runs.
10. **`/wait lift_idle` waits for the release.** A lift is settled only when idle, with no lift grant held or claimed and
    no request of the arbiter on it undecided (`IsLiftSettled`).
    - **Test (scenario, "Lifts 2c").** With client 0's latch paused after its ride, the carriage is idle but not settled;
      it is settled once the release is decided.

**Queue limit.** A lift queues at most five stops (`FSCLift::MaxQueuedStops`, what its published state carries); a
sixth is refused at input (`LIFT_QUEUE_FULL`). **Test `Grants.LiftQueueLimit`:** five accepted, the sixth refused.

**Found by this round's game regression: door ids.** Instances of one door entity without a port shared one door id
(the rig's owner entity is the instance's entity name, the same for each). On the C2 these are the three corridor
circle doors (14–16) and the four 4 m door components (26–29). With the state-driven watch, a single-player run
presented door 14's state on doors 15 and 16, and door 26's on 27–29 (`out/n5b/r9-game`: 28 of its 33
`DOOR_REMOTE` lines, on doors never written; the other 5 are the Garage-retrieved C2 taking its doors' last state). Two players would also have contended for one resource
for different doors. Where several rigs share the place, fragment and joint, each now also carries its order among
them in the ship's doors (`SCGrants::DoorId`); interactions of one rig keep one id, and a door with a unique key keeps
its id.
- **Test `Grants.DoorIds`.** Three rigs of one entity and a unique one: four ids, the two interactions of one rig
  share theirs, another instance of the ship has the same ids, and the unique door keeps the plain id.
- **The rerun** (`out/n5b/r10-game`): see "Single player and the viewer".

Deferred, as the round allows: retry backoff for a persistently obstructed follower; the Garage floor retrieval
(pre-existing, below).

## Review fixes, round three (Astra, `out/review/n5b-astra-r3.md`)

Astra's third round ("merge after fixes") found the door correction fence and the low-frame-rate renewal resolved and
the Garage floor failure pre-existing (deferred, as recorded below). Blockers 1–7 are fixed as follows.

1. **Door orders from one snapshot.**
   - A shared order is resolved at the head of its queue from one successfully decoded registrar read
     (`ASCVehicle::ReadDoorSnapshot`: both bits and the epoch together). No-op success, the target's other bit and the
     write's fence all come from that snapshot, never from the local door. Its presentation on the door is
     presentation only.
   - **Never written:** the authored rest (closed, unlocked) at epoch 0, and the door always takes its first write.
   - **Unreadable or undecodable** (the denying arbiter, a failed read): the queued orders are refused ("Grant service
     unavailable"). No write at epoch 0, no success.
   - **Refusals.** The early local refusal before the read is gone. Access checks stay this instance's, with the
     snapshot's lock (`DoorOrderRefusalAt`). The check at grant time uses the granted lock.
   - **Seat gateways** always order in a shared game, and wait for their grant.
   - **Correction.** It now writes the order's bit as the door took it and the other bit as written, never a stale
     local bit.
   - **Test.** The correction race now triggers the refusal at grant time through a local access check: cargo is
     reported in the ramp's doorway after client 0's close was queued ("Cargo in the doorway (test)"). A local lock no
     longer works, because the lock now comes from the registrar. Client 1's later open stands, and client 0's
     correction is denied (`correction_denied=1`).
2. **Seat `Leave`.**
   - `Stop` during `Leave` is a no-op: a second `Explore` no longer stands the character up; only `Teardown` does.
   - An uncached `Release` reads holder, fence and pose from one successful grant view.
   - `UC_BUSY` keeps the release pending (`DeferredReleases`, retried at the next latch). A terminal error answers
     unknown.
   - A release undecided for 2 s is reconciled every 0.5 s against a successful view: not this actor's and walking is
     a walking baseline (`SEAT_RELEASE_BASELINE`).
   - **Test.** The held-queue test now calls `Explore` twice. The character stayed seated after each, with the seat
     held in the registrar, and stood up only once the registrar freed the seat.
3. **Lifts.**
   - **Doors published.** The lift's published state now carries its door state at the stop (bit 42; the queue holds
     five stops). A follower at rest at that stop opens or closes its doors to match before it acknowledges the
     revision.
   - **Followers only present.** A lift's own consequences (`Host.Emit`, gateway reopenings) are shared door writes
     only where this instance operates the lift (`OperatesLift`), and are never presses (no claim). Elsewhere they are
     local presentation.
   - **On loss.** The lift's unsent door writes are dropped (one in flight is abandoned before it is sent: the arbiter
     no longer submits abandoned requests). The arbiter drops its queued values under the lost fence
     (`DropQueuedUses`). A leg still moving finishes as presentation.
   - **`sc.Doors.Play`** refuses lift-driven rigs in a shared game.
   - **Test (handoff while moving).**
     - Client 0 takes the lift between the decks and stalls (queue and latch held), keeping its carriage moving while
       its cache still says it holds the lift. Its lease expires, and client 1 claims.
     - Client 0 resumes while its carriage is Moving: its control ended while moving (`LiftLossesWhileMoving` + 1).
     - None of its writes from the stall onward took effect (`old_writes=0`).
     - Both end at client 1's stop with the same door state and gate.
4. **Vehicle teardown.** Each lift grant keeps its release handle. `ASCVehicle::EndPlay` releases held lifts and
   abandons claims in flight (`ReleaseLiftsOnTeardown`).
   - **Test.** Client 0 stores its C2 while its carriage moves. The lift lease is free 24 ticks later (an
     expiry would take 600), and client 1 claims the lift.
5. **Slot 0 identity.**
   - A placement identity is bound to the one placement it was given for. It is stamped on the actor when the actor
     is assigned (`USCViewerSubsystem::StampPlacementShipId`: the primary's three assignment sites and
     `FSCVehicleInstances::Finish`) and consumed.
   - `FinishLoad` and a failed instance drop an identity no actor consumed.
   - `ShipId` no longer reads the slot's mapping.
   - **Test.** After the scenario's and the Garage's C2 primaries, the client whose C2 was stored loaded the Golem into
     slot 0 the ordinary way (`LoadEntity`, as `/load` does). It is local, with the immediate arbiter, and not the C2's
     fleet id.
6. **Terminal session errors** are handled centrally (`FailSession`). `UC_PANIC`, `UC_POISONED`, `UC_STOPPED`,
   `UC_INCOMPATIBLE` and `UC_UNSUPPORTED`, from any read or submit, close the session and answer every queued,
   in-flight or deferred caller once with `bUnknown`. The instance then fails closed. A request made afterwards is
   answered at once, and nothing is retried forever.
   - **Test `Grants.PIE.SessionFailure`.** A poisoned read with a claim and a write outstanding answered each exactly
     once (unknown). The session failed closed onto the denying arbiter, and the other client kept arbitrating.
7. **Immediate-arbiter unlock.** A satisfied lock or unlock order cancels a pending secure, as on `main`.
   - **Test `Grants.ImmediateUnlock`.** An unlock of an unlocked door clears `bSecurePending` inside the call.

8. **Found by this round's regression runs.**
   - **The hatch on a fenced reopen.** With the gateway reopen now a fenced write for the operator, `c2-lift.ps1`'s
     ground leg was blocked by the belly hatch (`out/n5b/r6-game`): the lift saw a closed hatch that was not yet moving
     while its open waited one round trip. A door whose fenced write is pending now counts as moving for the lift's
     gateway checks (`Host.IsDoorMoving`, `SweepLiftLeg`), so the lift waits for it.
   - **`/wait lift_idle`.** It now also waits until the lift has no grant pending or held (WP-H1). Before, an input still
     waiting for its claim left the carriage idle for a frame or two, and a script's next step ran early
     (`out/n5b/r7-game`).
   - **An order for a door that does not exist** is answered "No such door" at once, as before the early refusal was
     removed.

Deferred, as the round allows: retry backoff for a persistently obstructed follower (it writes nothing shared).

## Review fixes, round two (Terra, `out/review/n5b-terra-r2.md`)

Terra's second round found findings 1, 2, 5, 8 and 9 of the first round resolved, and these open. Each is fixed and
tested in the scenario test on the real C2 (`UnrealCitizen.Grants.PIE.Scenario`, section "Round two" below) or in the
new arbiter test `UnrealCitizen.Grants.PIE.Conditional`.

1. **Door correction race (r1 #3, r2 #3).**
   - `ISCArbiter::WriteAt(key, value, expected epoch)` is the same atomic `UC_SET`, conditional on the epoch the caller
     names (`Write` is `WriteAt` at the epoch observed now). No Rust change: `Action::Set` already applies only at the
     request's epoch.
   - The correction after a write the door did not take as written is now `WriteAt` at that write's terminal epoch.
     Denied, the door presents the registrar's newer value. The order behind it waits for the correction.
   - **Test, arbiter.** A's write is granted at terminal epoch 1, and B's later write at 2. A's correction at epoch 1 is
     denied, carries B's value, and B's value stands at epoch 2.
   - **Test, vehicle.** On the C2's rear ramp, client 0's open is granted, then refused when it comes to move: its door
     was locked locally meanwhile, so the result is "Locked". Its correction is held back (`ASCVehicle::DoorCorrectionTestHook`)
     until client 1's close has landed after it. The correction is denied (`correction_denied=1`), client 1's value
     (closed, unlocked) stands with nothing after it, and client 0 presents it.
2. **Door no-op success from a stale presentation (r2 #2).**
   - Every order is resolved at the head of its door's queue against the registrar's value and epoch, read together
     (`ASCVehicle::SyncDoorFromRegistrar`, which presents that value first).
   - **Resolution.** An order already satisfied there succeeds without a write. Otherwise its target is built from that
     value, both bits included, and written conditional on that epoch.
   - **Contention.** A write that lost to another actor's is resolved again against the newest value: satisfied by it,
     it succeeds; otherwise "Door in use". In the ramp race the loser's open is now satisfied by the winner's (both
     answer ""), with one write (epoch + 1) and one denial.
   - **Test, stale no-op.** Client 1's watch is paused, so its ramp still shows open after client 0 closed it. Its open
     order wrote (epoch 2 → 3, value open) instead of succeeding as a no-op.
   - **Test, other bit.** Client 0 closed and locked the ramp. Client 1, still showing it unlocked, played it open under
     its fence. The write kept the registrar's lock (`kept_lock=1`).
3. **Lift divergence (r1 #4, r2 #1).**
   - **Publishing.** The holder publishes every change of the lift's state (`ASCVehicle::PublishHeldLifts`, at every
     vehicle tick and after each input): the stop it is at, its target, and the queued stops in order (`FSCLiftIntent`
     in the lift's value, with a revision). Its final state goes out before it releases the lift.
   - **Following.** A follower reconciles each new revision (`ASCVehicle::ReconcileLift`). It requests the revision's
     stops, and cancels its own queued stops that the revision does not hold. It acknowledges the revision only once
     applied, and never while it holds or claims the lift itself. The game's 10 Hz watch hands it the registrar's state
     and no longer marks a value seen before it is applied.
   - **Loss.** A denial, a superseded claim or a lost lease ends local control (`EndLiftControl`). Queued inputs are
     dropped and the lift is reconciled with the registrar at the next watch.
   - **Recovery.** A follower idle away from the authoritative final stop (a blocked leg, a missed revision, a holder
     gone mid-trip) is sent there again, at most every 2 s (`LIFT_RECOVER`). The registrar keeps the last state after a
     release or an expiry.
   - **Tests on the C2** (all in the scenario test):
     - *Queued stops and a denial.* Client 0 calls the lift and, holding it, queues a second stop. Client 1 presses
       meanwhile and is denied, its input dropped. The holder published 7 transitions, and both lifts ended at the
       holder's last stop (1).
     - *A blocked follower.* With client 1's watch paused, client 0 takes the lift to the top deck and releases it.
       Client 1 then reconciles once, and its recovered leg is cancelled at once, as a blocked leg is. The next watches
       sent it there again (`lift_recoveries=2`), and it reached the top deck.
     - *The holder lost mid-trip.* Client 0 takes the lift down and stalls (queue and latch held: no renewal, no
       release). Its lease expires. Client 1 takes the lift to stop 1. Client 0 resumes without control and follows:
       both ended at stop 1 (`lift_loss_end=1,1`).
4. **Seat release (r1 #7).**
   - **The handle.** The seat runtime releases through its cleanup handle (`FSCGrantReleaser`), which now reports the
     outcome. The arbiter that granted the seat keeps its fence until the terminal.
   - **`Stop` while seated.** With the vehicle and the character alive (a vehicle or kit change, a new exploration, an
     entry or exit that cannot go on), `Stop` enters phase `Leave`. The character stays seated until the release is
     confirmed or the registrar shows it walking. `Teardown` (the character or vehicle going, or `bUnknown`) is the
     only immediate path.
   - **A denied release.** It goes again every 0.5 s through `Release`. Without a cached grant, `Release` now asks the
     registrar: held there by this actor, it releases under the registrar's fence; not held, it answers not granted
     with the authoritative pose, never a success for "nothing held". At worst the lease expires, and expiry is a
     walking baseline.
   - **Test, vehicle.** Client 0 sits in the pilot seat, and its queue is held. Re-exploring the same ship (a live
     vehicle change) left it seated with the seat held, and still seated a second later. Once the queue resumed, it
     stood up only after the registrar showed the seat free and its pose walking.
   - **Test, arbiter.** Seat and pad claims made past the cache were released under the registrar's fence. Released
     again with nothing held, both were answered not granted inside the call, the seat with the walking pose
     (`registrar_releases=2 not_held=2 not_held_granted=0 seated=0`).
5. **Ad hoc ship ids (r1 #6).** Ad hoc ships are **local-only**; none gets a persistent identity at creation.
   - A ship with no placer-given identity is local (`SCGrants::IsLocal`). `SCGrants::For(ship)` gives a local ship the
     immediate arbiter, so its seats, doors and lifts never derive a shared key or reach the registrar. Two clients with
     different spawn histories cannot collide on them.
   - The entity-plus-ordinal id is gone: a local ship's id is its entity and actor name, used in its instance only.
   - A ship not yet registered as an instance (still importing or being placed) is local for now, and nothing is kept,
     so its placer's identity still applies.
   - The game's watch skips local ships.
   - **Test.** Client 1's extra Golem, spawned ad hoc, is local. Its arbiter is the immediate one, and its door order was
     decided inside the call and never reached the registrar (epoch 0). The scenario's C2 is not local.
6. **Found by this round's regression run: a lease lost to a low frame rate.** In the first game run after these fixes
   (`out/n5b/r4-game`), `garage.ps1`'s retrieval of the C2 to the bay was rolled back ("Lost the ship's fleet grant").
   - **Cause.** While the prepared C2 was placed, the editor ran at about 9 frames per second for 10 s. The arbiter read
     the registrar's tick, which drives renewal, only at its 30-frame held check (when nothing else was in flight). At
     that frame rate the checks were 3 s apart, and the fleet and pad leases expired (tick 34493) before a renewal was
     due.
   - **Fix.** The held check now also runs at least every 0.25 s (`HeldCheckSeconds`).
   - **Result.** The rerun's `garage.ps1` retrieval stood (below). The provisional renewal row of the §4 register
     notes it.

## The Garage floor retrieval: a pre-existing failure

Terra asked for evidence that the floor-retrieval failure of `garage.ps1` is not caused by N5b, and whether the
placement search exhausted its candidates.

**Method.** The same scenario and inputs ran on `main` and on this branch.
- **`main`.** This checkout was switched to `main` (35a7f80, this branch's base), `ucsim.dll` was built from it
  (`game/scripts/build_ucsim.ps1`, stamp `source=35a7f80`), and `UnrealCitizenEditor` was rebuilt. Then the branch was
  switched back, the branch's `ucsim.dll` restored, and everything rebuilt.
- **Each run.** A fresh `-game -Scenario=c2_hangar` instance, settled, then `garage.ps1`'s steps with the same arguments
  (`-BayEntity CRUS_Starlifter_C2 -FloorEntity DRAK_Golem -CheckAboard -SkipPaint`), through a session copy of the
  script that leaves out the occupied-bay step. `main` does not detect the prepared C2 on the bay, so that step would
  stop it, and placing a Golem there would change the world before the floor step. Both runs then went straight from
  the primary lifecycle (pairing, aboard refusal, store, retrieve) to the floor retrieval.
- Drivers: `cmp-garage-run.ps1` and `garage-cmp.ps1` in the session scratchpad. Records:
  `out/n5b/garage-cmp-main` and `out/n5b/garage-cmp-branch`.

| | `main` (35a7f80) | This branch (7001d1c) |
| --- | --- | --- |
| Primary lifecycle | passed | passed |
| Floor retrieval of the Golem | **fails**: `DRAK_Golem unavailable: candidate limit reached: 60000 candidates (50547 in keep-out boxes, 6437 without flat floor at -5 cm, 3016 blocked)` | **fails**, identically: `DRAK_Golem unavailable: candidate limit reached: 60000 candidates (50547 in keep-out boxes, 6437 without flat floor at -5 cm, 3016 blocked)` |
| `VEHICLE_FLOOR_SEARCH` | `area_xy_cm=(-18187,-12788)..(18187,12788) datum_cm=-5.0 tolerance_cm=30.0 contact_probes=41163 missed_probes=3707 contact_z_cm=-497.2..26.0` | identical: `area_xy_cm=(-18187,-12788)..(18187,12788) datum_cm=-5.0 tolerance_cm=30.0 contact_probes=41163 missed_probes=3707 contact_z_cm=-497.2..26.0` |
| `VEHICLE_PLACE` | `found=0 tested=60000 envelope_m=21.9x8.1x11.7 floor_z=-5.0 lanes=7 keep_out=8` | identical: `found=0 tested=60000 envelope_m=21.9x8.1x11.7 floor_z=-5.0 lanes=7 keep_out=8` |

**Result.** The failure is pre-existing: `main` fails the same step with the same search inputs and the same counts.
N5b does not cause it.

**The search stopped at its cap; it did not exhaust its candidates.**
- `FSCVehiclePlacement::FindFreeFloor` lays candidates on a grid one quarter of the envelope's short half-extent apart,
  clamped to 1–5 m. For the Golem that is 101.25 cm, over the environment's bounds (363.7 × 255.8 m).
- That gives 360 × 253 = 91,080 candidates per yaw, and 364,320 over its four yaws.
- `MaxCandidates` is 60,000. The search stopped inside the first yaw, after 65.9 % of its points and 16.5 % of the
  whole, nearest the C2 first. The other three yaws were never tried.
- So it is unknown whether a free spot exists. The earlier wording, "the hangar has no free-floor spot", was wrong
  and is withdrawn.
- The candidates were mostly in keep-out boxes (50,547 of 60,000). Those are the C2's envelope, the bay and the
  hangar's seven cargo access lanes.
- Why the search stops short (its cap, its area, the grid step against the lanes) is the floor placement's own matter,
  outside N5b, and is left as it is in this PR.

## Review fixes (Terra, `out/review/n5b-terra.md`)

1. **P1, a late success treated as authority.**
   - `UUCGrantSubsystem::Resolve` compares the terminal with the registrar's current state, read in the same view.
   - A claim is usable only when this actor is the holder at the terminal epoch and the lease has not expired.
     Otherwise it is delivered with `bGranted=false, bSuperseded=true`, is never installed in `Held`, and has no
     side effect. The seat stands up, and the Garage refuses and releases.
   - A renewal answered under another holder or epoch is a lost lease.
   - Test `UnrealCitizen.Grants.PIE.DelayedLatch`:
     - A's latch is paused right after its claim. The registrar grants it at tick 36.
     - A never reads it, so it is never renewed, and it expires 600 ticks later.
     - B claims and gets the seat at epoch 3.
     - A's latch resumes 10.0 s after the request, and A receives `superseded=1`, current holder B. A neither holds
       nor verifies the seat, and its authoritative pose is walking (pose epoch 3).
2. **P1, Garage authority through asynchronous placement.**
   - Every Garage claim carries `OnLost`. A loss during a placement marks it, and a loss while out drops the key.
   - **Before placement:** all fences (fleet ship, pad, the occupant's fleet ship) are read back from the registrar
     (`ISCArbiter::Verify`) before anything is stored or placed.
   - **At completion:** when the placement completes (`FinishRetrieve`), its fences are verified again. A placement
     that lost one is rolled back (`GARAGE_PLACEMENT_ROLLED_BACK`, the ship removed), and its row reports why.
   - **Store:** a store verifies the fleet fence before it commits; the cached `Holds` is not used at commit points.
3. **P1, a superseded door write applied.**
   - **Atomic write.** A door write is now one atomic registrar operation, `UC_SET` (`Action::Set` in uc-rules),
     instead of claim, use and release. It is granted only at the current epoch, which it advances, so it cannot split
     across ticks and a stale writer loses.
   - **Superseded outcome.** A write granted but superseded by a later one when it is read is delivered as
     superseded: the door does not move, and it presents the latest granted value, which the outcome carries.
   - **Correction.** The corrective write after a refused move is an atomic write at its own fence, so a later actor's
     write still wins.
   - **Orders** stay queued per door, in order.
   - **Test `UnrealCitizen.Grants.PIE.StalledDoorWriter`:**
     - A writes "open" and stalls; the registrar applies it at epoch 1.
     - B's later "closed" wins at epoch 2. A write under A's fence 1 is denied.
     - A resumes and receives `superseded=1` with the value closed.
4. **P1, unfenced cargo, environment-access and lift writes.** Fenced, not deferred.
   - **Lifts.** uc-rules gains `Resource::Lift` (ucsim `UC_LIFT`); a lift is one claimable resource.
     - `ASCVehicle::LiftInput` puts every press that reaches a lift's carriage or a stop, and the `sc.Lift.Call`,
       `Request` and `Doors` console orders, under that grant. While the instance holds the grant the input acts at
       once; otherwise it queues and the lift is claimed; a denial drops it.
     - The carriage and the doors it drives move under the grant.
     - The holder publishes its target stop (`Use`) and releases when the lift is idle. Another actor's target is
       requested locally.
     - The scenario test races the C2's lift: holder actor 1, epoch 1, target top deck; the other client followed
       (`remote_lifts=1`); both idle and released afterwards.
   - **Cargo and environment access.** These go through `ASCVehicle::FencedDoorPlay`, queued with the door's orders
     and played when granted:
     - cargo opens in `SCEnvironmentAccess`;
     - cargo closes and relocks in `RestoreCargoDoorLocks`;
     - doors an interaction delivers.
     A cargo grid waits while its access door's grant is pending. Ship Link's owner-cargo run (C2 hold doors 0 and 4)
     passes with them.
   - **Debug tools.** `sc.Doors.Play` uses the same fenced play in a shared-grants game. A pose reset presents the
     granted states again.
5. **P1, the bay occupant.**
   - **Cause.** The occupant check compared each ship's lowest point with the elevator's top. The prepared C2 reaches
     18.8 m below it (`min_z=-1877.6` against `bay_top=-5.0`: its lift's ground stop).
   - **Identification.** The occupant is now the ship this Garage put on the bay under the pad's grant, else the ship
     standing over the bay: its origin within the bay, its occupied bounds reaching the top and rising above it.
     `FSCEnvironment::OccupiedBounds` also counts a prepared ship's attached level actors.
   - **Revalidation.** At commit, under the pad fence, the occupant must be the one the checks found (otherwise "The
     bay changed … retrieve again"), and it is stored only after its fleet fence verifies.
   - **Results.** The scenario test now sees the prepared C2 as the occupant (`occupant=0 confirm_store=1`).
     `garage.ps1` now passes its occupied-bay step (below). Its later floor-retrieval step fails in the free-floor
     placement search, and fails the same way on `main` (see "The Garage floor retrieval").
6. **P1, resource ids depending on local history.**
   - A ship's id is assigned once and kept (`ASCVehicle::GrantShipId`). The placer gives the instance its id before
     placement (`USCViewerSubsystem::SetPlacementShipId`): the Garage and a scenario give a fleet ship
     `FleetShipId(owner, entity)`. Round two replaces the ad hoc fallback: such a ship is local (round two, 5).
   - Seat, door and lift ids derive from it.
   - The scenario test checks the C2's id (`5aed7251c35cfdb6`, the fleet ship's) in both clients. Client 1 then
     spawns an extra Golem (its own id), removes it, and changes the C2's owner and back. The C2's ship and door ids
     are unchanged.
7. **P1, the seat release and teardown contract.**
   - **Cleanup handle.** The seat runtime takes a cleanup handle at the claim (`ISCArbiter::Releaser`), independent of
     the vehicle and the character. A claim in flight when the entry stops, or when the vehicle or character goes, is
     abandoned (`ISCArbiter::Abandon`): its callback never runs, and the arbiter releases it once granted.
   - **Exit.** Walking resumes only on a confirmed release, or on a refused one whose authoritative pose (`bSeated` in
     the outcome) is already walking.
   - **Retries and unknown outcomes.** A release refused while still the holder is released again under the current
     fence. An unknown outcome (the session closed) is the teardown path, and closing hands every undecided caller
     `bUnknown`.
   - **Test `UnrealCitizen.Grants.PIE.Abandon`:**
     - An abandoned pad claim is granted and then released by the arbiter at epoch 2, with 0 callbacks.
     - Ending PIE with a claim in flight answered its caller once with `unknown=1 granted=0`.
8. **P1, fail closed.**
   - A grant session that fails to open logs `UCGRANT_FAIL_CLOSED` and raises the anomaly `grant_session_failed`. The
     provider then returns `SCGrants::Denying()`, which refuses every request inside the call with `bUnknown`.
   - The immediate arbiter remains only for the viewer, commandlets and `-UCNoGrants` / `-UCNoSim`.
   - Test `UnrealCitizen.Grants.PIE.FailClosed`: with both sessions failing, a claim and a door write in each client
     are refused, and no registrar exists (`registrar=0`, toy sessions only).
9. **P2, terminal accounting.**
   - Terminals are counted per request id (`TerminalsOf`, `duplicate_terminals`), not on the moving record.
   - Totals are asserted only once both clients have nothing queued or in flight.
   - The recorded summaries are from those runs, so `granted + denied = admitted` holds in each. The first record's
     "actor 1 … 15 granted" line came from a snapshot with one request still in flight.

`c2-doors-reopen.ps1` now reads the ship's door (`sc.Doors.Pose <door> ship`), not the hangar's door of the same
index. Its sensor phases pass (below).

## What was built

- **`crates/uc-rules`, `crates/ucsim`.** `UcApi` is 296 bytes, and the ABI stays v2. Tests are in
  `uc-rules/tests/grants.rs` (4 new) and `ucsim/tests/registrar.rs` (2 new).
  - `Action::Renew` / `UC_RENEW`: renewal under the fence; a pilot seat renews flight control with it.
  - `Grants::add_seats` / `uc_registrar_seats`: seat mappings added later.
  - `Action::Set` / `UC_SET`: the atomic fenced write.
  - `Resource::Lift` / `UC_LIFT`: a lift carriage as one claimable resource.
  - Several registrars per process.
- **`plugins/SCBridge`.**
  - `SCGrants.h/.cpp`: the arbiter interface (with `WriteAt` and a releaser that reports its outcome); the immediate and
    denying arbiters; ids assigned at placement; local ships (`IsLocal`, `For(ship)`); the lift state value
    (`FSCLiftIntent`, `LiftValue`, `DecodeLift`).
  - `SCSeatRuntime`: claim, release through the cleanup handle, abandon, phase `Leave` and `Teardown`.
  - `SCShipLinkDoors.cpp`: per-door queue, resolution against the registrar (`SyncDoorFromRegistrar`), conditional
    writes and corrections, `FencedDoorPlay`, presentation.
  - `SCVehicleLifts.cpp` / `SCLiftCommands.cpp`: `LiftInput`, `PublishHeldLifts`, `ReconcileLift`, `EndLiftControl`.
  - `SCEnvironmentAccess.cpp`, `SCLightControl.cpp`, `SCEnvironment` (`OccupiedBounds`), and
    `SCViewerSubsystem` (`SetPlacementShipId`, `StampPlacementShipId`: an identity bound to one placement), `SCVehicle.cpp`
    (`EndPlay` releases lifts).
- **`game/Source/UnrealCitizen`.**
  - `Sim/UCGrantSubsystem.*`: the ucsim arbiter.
  - `Sim/UCGrantRpc.cpp`: `/grants/*` ([WP-H1](../../docs/work-packages/WP-H1-rpc-harness.md)).
  - `SCGarageSubsystem`: grants, commit fences, the occupant, identity.
  - `UCScenarioSubsystem`: the scenario ship's identity.
  - `Cargo/SCCargoDiscovery.cpp`: access waits for its grant.
- **`game/Source/UnrealCitizenEditor`.**
  - `UCGrantPIETests.cpp`: the Authority and Scenario tests.
  - `UCGrantReviewTests.cpp`: DelayedLatch, StalledDoorWriter, Abandon, Conditional, SessionFailure, FailClosed.
  - `Sim/UCGrantTests.cpp` (game module): Ids (the lift value with its door bit), Immediate, ImmediateUnlock.

## Authority gate, arbiters (`UnrealCitizen.Grants.PIE.Authority`)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 2 -OutDir out/n5b/r11-all`. It runs 39 tests
per run in fresh editor processes: the N1b `UnrealCitizen.Sim.*`, `SCBridge.Automation.*` and `UnrealCitizen.Grants.*`.
Round two adds `UnrealCitizen.Grants.PIE.Conditional`; round three adds `UnrealCitizen.Grants.PIE.SessionFailure` and
`UnrealCitizen.Grants.ImmediateUnlock`; round four adds `UnrealCitizen.Grants.PIE.MidScanFailure`,
`UnrealCitizen.Grants.PIE.AckPendingTeardown`, `UnrealCitizen.Grants.UnwrittenRest` and
`UnrealCitizen.Grants.LiftQueueLimit`, and its game regression `UnrealCitizen.Grants.DoorIds`; round five adds
`UnrealCitizen.Grants.PIE.DeferredRelease`. Both runs had 39/39 green, exit 0, and 36 toy sessions opened and closed
(117 s and 111 s).

```
UCGRANT_GATE race requests=6 admitted=6 terminals=6 granted=3 denied=3 winners seat=0 pad=1 garage=0 latency_ms min=15.20 max=15.54 loser_row="Out in another session"
UCGRANT_GATE actor=1 submitted=13 admitted=12 granted=7 denied=5 duplicate_terminals=0 dropped_acks=1 retried_same=1 renewals=1 stale_dropped=1 stale_denied=1 busy=0 full=0
UCGRANT_GATE actor=2 submitted=8 admitted=8 granted=6 denied=2 duplicate_terminals=0 dropped_acks=0 retried_same=0 renewals=2 stale_dropped=0 stale_denied=0 busy=0 full=0
```

Actor 1 submitted 13 and had 12 admitted. The one not admitted is the walking sample dropped from the queue under the
old pose epoch, by design. Its 12 admitted requests are 7 granted plus 5 denied.

The second run had the same counts and winners, with latency 15.29–15.67 ms. Latency is one registrar tick plus the next
latch of the `-nullrhi` editor, so it follows that run's frame pacing.

The decision sequence (as in the first round's record, `out/n5b/r2-all/run1.log`; unchanged in round two):

```
UCGRANT_OUTCOME actor=1 id=1 claim seat bb005167c2c7269f epoch=0 granted=1 superseded=0 terminal_epoch=1 current_epoch=1 tick=36 admitted=35 due=36 holder=1
UCGRANT_OUTCOME actor=2 id=1 claim seat bb005167c2c7269f epoch=0 granted=0 superseded=0 terminal_epoch=1 current_epoch=1 tick=36 holder=1
UCGRANT_OUTCOME actor=2 id=2 claim pad a295b2a106de93f4 epoch=0 granted=1 ... holder=2        (actor=1 id=2: granted=0)
UCGRANT_OUTCOME actor=1 id=3 claim garage 7013fd81da527ff8 epoch=0 granted=1 ... holder=1     (actor=2 id=3: granted=0)
UCGRANT_OUTCOME actor=1 id=4 set door a3dd46bbfa8b06cc epoch=0 granted=1 terminal_epoch=1 tick=38   (its first admission dropped, retried)
UCGRANT_OUTCOME actor=1 id=5 release seat epoch=1 granted=1 terminal_epoch=2 tick=39
UCGRANT_OUTCOME actor=2 id=4 claim seat epoch=2 granted=1 terminal_epoch=3 tick=40
UCGRANT_OUTCOME actor=1 id=8/9/10 release/renew/use seat epoch=1 granted=0 terminal_epoch=3 tick=41 holder=2
UCGRANT_OUTCOME actor=2 id=6 renew seat epoch=3 granted=1 terminal_epoch=3 tick=54
```

Also asserted:
- **Pilot seat.** The pilot seat's grant carries the flight-control fence (ship, epoch 1). The winner is seated on
  the ship's frame at pose epoch 2; the loser walks at 1.
- **Renewal.** With the margin raised to 598 ticks, the holder renewed twice with the same holder and epoch and a later
  expiry.
- **End.** After the releases every holder is 0. After end PIE no session is left and the registrar is destroyed.

## Review cases (`UCGrantReviewTests.cpp`, the same runs, identical in both)

```
UCGRANT_REVIEW delayed_latch a_granted_at=36 a_superseded=1 holder=2 epoch=3 a_pose_epoch=3
UCGRANT_REVIEW stalled_writer a_epoch=1 current_epoch=2 a_superseded=1 value=1 stale_denied=1
UCGRANT_REVIEW abandoned epoch=2 holder=0 callbacks=0
UCGRANT_REVIEW pie_stop answered=1 unknown=1 granted=0
UCGRANT_REVIEW correction a_epoch=1 b_epoch=2 fix_granted=0 value=1 epoch=2
UCGRANT_REVIEW release registrar_releases=2 not_held=2 not_held_granted=0 seated=0
UCGRANT_REVIEW fail_closed refusals=2 registrar=0 live_sessions=2
UCGRANT_REVIEW session_failure calls=1,1 unknown=1,1 failed=1 denying=1 b_granted=B     (B is 0 or 1 by run)
UCGRANT_REVIEW mid_scan first_granted=1 first_calls=1 second_unknown=1 second_calls=1 lost=1
UCGRANT_REVIEW ack_pending_teardown epoch=2 holder=0 retried_same=1 callbacks=0
UCGRANT_REVIEW unwritten_rest starts_open_lock=4 starts_closed_lock=3
UCGRANT_REVIEW lift_queue accepted=5 sixth_refused=1 queued=5
UCGRANT_REVIEW door_ids distinct=4 shared_rig=1 same_across_instances=1
UCGRANT_REVIEW deferred_release old_granted=0 holder_is_a=1 epoch=3 deferred=2 deferred_abandoned=1
```

Door values are `1 + open + 2 × locked` (0 is never written): `unwritten_rest` wrote (open, locked) = 4 for the door
that starts open and (closed, locked) = 3 for the one that starts closed.

In SessionFailure, A's claim was admitted before A's session broke. Whether the registrar granted it first decides B's
outcome (`b_granted` 0 or 1). A granted lease of a closed session stays fenced until its expiry, as N5a specifies.

The FailClosed test expects the failure's error lines (`UCGRANT_SESSION open failed`, `UCGRANT_FAIL_CLOSED`,
`GRANTS_UNAVAILABLE`), because a real failure must surface as errors.

## Authority gate, real paths (`UnrealCitizen.Grants.PIE.Scenario`)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 1 -Filter UnrealCitizen.Grants.PIE.Scenario -Extra -Scenario=c2_hangar -OutDir out/n5b/r11-scenario`:
pass, exit 0. Both PIE clients run the prepared `c2_hangar` scenario. Round four's `out/n5b/r10-scenario` passed with
the same results for its cases. `out/n5b/r9-scenario3`, before the door-id fix,
passed with the same case results (actor 1 there: `submitted=372 admitted=366 remote_doors=0`; actor 2:
`remote_doors=10`). The two runs before it stopped in the new poison block, both on
the test's own setup: `r9-scenario1` drove first person on a client not in it, and `r9-scenario2` drove it before the
Garage's C2 had loaded on that client. The block now waits for that C2 and enters first person itself.

```
UCGRANT_GATE scenario actor=1 submitted=383 admitted=377 granted=373 denied=4 duplicate_terminals=0 pose=274 pose_granted=272 stale_dropped=0 stale_denied=2 remote_doors=1 seats=10
UCGRANT_GATE scenario actor=2 submitted=129 admitted=129 granted=123 denied=6 duplicate_terminals=0 pose=102 pose_granted=102 stale_dropped=0 stale_denied=0 remote_doors=10 seats=2
UCGRANT_GATE scenario seat_winner=0 pose_epoch=2 flight_epoch=1 loser_prompt="…Seat occupied" ramp.0="" ramp.1="" ramp_open=1 ramp_epoch=1 ramp_denied=1 remote_doors=0 extra_local=1 extra_shared=0 ship_id=5aed7251c35cfdb6 extra_id=2bbf5c8bdf7ce45c occupant=0 confirm_store=1 lift_holder=1 lift_epoch=1 remote_lifts=1 stale_noop_epoch=2->3 kept_lock=1 correction_denied=1 fix0="Cargo in the doorway (test)" door_epoch=11 lock_refused="Owner access required" lock_value=1 lock_epoch=12->14 cargo_value=2 cargo_relocked=1 lift_queue_end=1 lift_publishes=8 lift_recoveries=2 follower_doors_follow=1 follower_gate_open=0 settled_after_release=1 lift_holder_after=0 lift_loss_end=2,2 lift_loss_moving=1 gate=1,1 old_writes=0 seat_live_change=released_first explore_twice=1 stalled_reentry_held=1 deferred_retired=1 deferred_reentry_held=1 teardown_release_ticks=32 garage_winner=0 loser_row="Out in another session" pad_holder=2 golem_row="The bay is reserved in another session"
UCGRANT_GATE scenario identity slot0_reload_local=1 slot0_id=2bbf5c8bdf7ce45c fleet_c2=5aed7251c35cfdb6
UCGRANT_GATE scenario poison pilot_stood=1 losses=1 failed=1
```

Actor 1 submitted 383 and had 377 admitted. The 6 not admitted were dropped before they were sent: the 5 lift values
queued under the lease lost in the handoff, and the stalled seat release retired on its walking baseline. (The
deferred release of round five was retired before it was ever queued.) Its 377 admitted are 373 granted plus 4 denied
(two of them stale walking samples).

1. **Seat.** Both first persons pressed E at the pilot seat in one frame. One was granted (`SEAT_GRANTED … pose_epoch=2
   flight_epoch=1`), and the other was denied and stayed walking, prompt "Seat occupied". The winner stood up; the
   release was granted and the seat was free.
2. **Door.** Both ordered the rear ramp open in one frame through `OrderShipDoor`. One atomic write won (epoch + 1,
   value open), and the other was denied (`ramp_denied=1`). That order was resolved against the winner's value, which
   satisfies it, so both answered "". Both ramps ended open.
3. **Identity.** The C2 is `5aed7251c35cfdb6` (the fleet ship's id) in both clients. It was unchanged after client 1
   spawned and removed an extra Golem and changed the C2's owner and back. The extra Golem is local
   (`extra_local=1`): its arbiter is the immediate one, and its door order never reached the registrar.
4. **Bay occupant.** A Golem retrieval to the bay in client 0 answered `confirm_store` with occupant 0: the prepared
   C2.
5. **Lift race.** Both clients called the C2's lift to the top deck in one frame. Actor 1 holds it (epoch 1), and its
   published state ends at the top deck. The other client's call was denied, and its lift followed the holder's state.
   Both reached the top deck, went idle, and the grant was released.
6. **Round two** (see "Review fixes, round two"):
   - **Doors.** A stale no-op wrote (epoch 2 → 3). A fenced play kept the registrar's lock. In the correction race the
     correction was denied, and client 1's value stands at epoch 10.
   - **Lifts.** Queued stops and a denial ended at the holder's last stop (1), after 7 published transitions. A blocked
     follower recovered with 2 recoveries. After the holder was lost mid-trip, both ended at the new holder's stop.
   - **Seat.** A live vehicle change waited for the release.
7. **Round three** (see "Review fixes, round three"):
   - **Doors.** The correction race now uses a doorway access check (`fix0="Cargo in the doorway (test)"`), and the
     correction was denied.
   - **Lift handoff while moving.** Client 0's control ended with its carriage moving (`lift_loss_moving=1`), and none of
     its writes took effect (`old_writes=0`). Both ended at stop 2 with the same gate (`gate=1,1`). The 5 lift values it
     had queued were dropped.
   - **Lift teardown.** Storing the ship mid-leg freed the lift 24 ticks later, and client 1 claimed it.
   - **Seat.** Two explorations while the release was pending: the character stayed seated through both.
   - **Slot 0.** An ordinary load after the fleet primaries is local (`slot0_reload_local=1`, not the C2's fleet id).
   - **Round four** (see "Review fixes, round four"):
     - **Refused lock.** `lock_epoch=12->14`: the write, then its correction back to closed and unlocked.
     - **Cargo.** The cargo open was written as (open, unlocked) (`cargo_value=2`), then relocked.
     - **Follower.** A follower one leg behind closed its doors to the published state (`follower_doors_follow=1
       follower_gate_open=0`).
     - **Lift settled.** The lift was settled only once its release was decided.
     - **Stalled release.** It was retired (`stalled_reentry_held=1`).
     - **Identity.** The failing fleet load left no identity.
     - **Poisoned session.** A seated pilot stood up when the session was poisoned (`pilot_stood=1 losses=1`).
   - **Round five** (see "Review fixes, round five"): the busy release was deferred
     (`UCGRANT_RELEASE_DEFERRED … fence=9 handle=8000000000000001`), retired by the walking baseline
     (`deferred_retired=1`), and the same-seat re-entry held through the deferred servicing (`deferred_reentry_held=1`).
8. **Garage.** Each client stored its C2, then both retrieved it to the bay in one frame. Client 0 got the fleet grant
   and the pad; client 1 was denied both, and its row names the holder. Client 0's C2 was in its hangar.
9. **Pad.** Client 0 stored the C2. Client 1 then retrieved the C2 to the bay while client 0 retrieved the Golem to it.
   Both fleet grants were granted, the pad went to the first to ask (actor 2), the Golem retrieval was refused for the
   bay, and its fleet grant was released.

## Single player and the viewer

The repository's automation ran in two setups:
- **The game.** The prepared `c2_hangar` scenario in `-game`, where the ucsim arbiter is live and every exclusive action
  waits one round trip.
- **The viewer.** No ucsim (the immediate arbiter), with the C2 loaded from the archive into `hangar_xltop_001` and the
  camera in first person.

Session scratch drivers ran the scripts in the order below on the final build (`out/n5b/r11-game`,
`out/n5b/r10-viewer`; round five changes only the game module, which the viewer does not load). `out/n5b/r10-game`
(round four) and `out/n5b/r9-game` (before the door-id fix) had the same results.

| Automation | UnrealCitizen (`-game`, ucsim) | Viewer (immediate) |
| --- | --- | --- |
| `viewer/scripts/rpc/c2-doors-reopen.ps1 -Cycles 3` (sensor door 14 and pad door 26, three cycles each) | **12/12 phases `PHASE_OK`**. Every press and sensor open or close went through `DOOR_GRANT` (52 granted over the whole run, none refused). | **12/12 `PHASE_OK`** |
| `viewer/scripts/rpc/c2-lift.ps1` (after `sc.FP.Noclip 0`; the doors script leaves noclip on) | **Pass**, all 13 steps, every press under the lift's grant | **Pass**, all 13 steps |
| `game/scripts/rpc/walk-spike.ps1 -Phases traversal` (WP-N4: door, lift, ladder, seat while the universe moves, and in the control) | **8/8 checks ok**, `failures: 0` | n/a (game only) |
| `game/scripts/rpc/ship-link.ps1 -RequireExterior -RequirePad -C2Cargo` | **PASS**: the rear ramp closes and locks with the pad's locked render; a visitor's open is refused; unlock then open; secure; light groups; owner egress; the owner's cargo unlock and relock of hold doors 0 and 4 under door fences | n/a (Ship Link is the game's) |
| `game/scripts/rpc/garage.ps1 -BayEntity CRUS_Starlifter_C2 -FloorEntity DRAK_Golem -CheckAboard -SkipPaint` | Every step to the floor retrieval passes: pairing, aboard refusal, store, the retrieval to the bay (it stood; see round two, 6), and the **occupied-bay step** (`confirm_store`, the C2 as occupant, `placed_here=1 on_top=1`). The floor retrieval fails in the placement search as on `main` ("The Garage floor retrieval"). | n/a |
| Pilot seat (`sc.FP.Teleport 3530 0 -162`, `sc.FP.AimAt`, E, E) | Prompt `E: Enter Pilot Seat`, `role=driver`, then `none` (in the traversal checks) | Prompt `E: Enter Pilot Seat`, `role=driver`, then `none` |

The grant counts of the game run (doors, lift, traversal, Ship Link, Garage and the scenario's play):
`submitted=997 admitted=997 granted=996 denied=0 duplicate_terminals=0 busy=3 renewals=38 renew_denied=0 lost=0 superseded=0 abandoned=0 unknown=0 pose_samples=795 pose_granted=795 remote_doors=3 seats_registered=4 remote_lifts=0 registrar_releases=0 releases_not_held=0 session_failures=0`.
The `/grants/state` snapshot was taken with one request still in flight (996 decided). The busy submits were kept and
admitted on the next frame; no release was deferred. The door watch's presentations (`DOOR_REMOTE`, five lines; the counter has 3)
are all the C2 retrieved by the Garage taking its doors' last registrar state (the rear ramp, front doors and front
ramp as Ship Link left them on the C2 it stored). Before the door-id fix (`out/n5b/r9-game`)
the same run had `remote_doors=33`, 28 of them doors 15, 16 and 27–29 following doors 14 and 26 (round four, "door
ids").

Script changes from the accepted round trip of latency (first round):
- `ship-link.ps1` reads the lock once no grant is pending.
- `garage.ps1` gains `-SkipPaint`: a prepared ship keeps the paint it was prepared with.
- `c2-doors-reopen.ps1` reads the ship's door (`sc.Doors.Pose <door> ship`).

## Lease renewal (provisional)

Recorded in the brief and the §4 register. The arbiter renews a held lease when 300 of its 600 TTL ticks are left,
every 5 s, keeping the fence. This covers seats, fleet ships, pads and lifts. A grant read after it expired is
superseded and never acted on. A stalled or closed client stops renewing and loses its leases 5–10 s later at expiry;
that is the N5a behaviour, measured by DelayedLatch. The held check, which drives renewal, reads the registrar every 30
frames and at least every 0.25 s (round two, 6).

## Pending

- Packaged builds (WP-N1's pending items) are made only on the owner's request. N5b adds nothing to package.
- The coordinator's check of the round-five fix.
