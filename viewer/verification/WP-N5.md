# WP-N5 verification: fenced grants in Unreal (N5b)

Brief: [`docs/work-packages/WP-N5-fenced-grants.md`](../../docs/work-packages/WP-N5-fenced-grants.md), "N5b Unreal
contract". This is the **Authority** gate of `docs/04-persistent-universe.md` §6. The runs are from 2026-11-29 on the
development machine: Ryzen 9 9950X3D (32 threads) and RTX 4090, Windows 11. The editor is the SCViewer fork of UE 5.9
(`scviewer/5.9`), running the UnrealCitizen editor target. `ucsim.dll` is the release build from
`game/scripts/build_ucsim.ps1`. Its stamp reads
`rustc 1.100.0 x86_64-pc-windows-msvc release flags=-Ctarget-cpu=x86-64 features=none source=b778dd5`.
The registrar delay is one tick (`uc.Grants.DelayTicks`).

This record replaces the first one after Codex Terra's review of PR #84 (`out/review/n5b-terra.md`, "do not merge").
"Review fixes" answers each finding. Every number below is from the runs after those fixes:
- `out/n5b/r2-all`: the suite, twice;
- `out/n5b/r2-scenario3`: the scenario races;
- `out/n5b/r2-game` and `out/n5b/r2-viewer`: the regressions.

## Verdict

| Gate item | Result |
| --- | --- |
| Exactly one winning grant per contested resource | **Pass.** Two PIE clients' arbiters raced a seat, a pad and a Garage retrieval in one frame: 6 claims, 3 granted, 3 denied, one winner each, in both suite runs. The real paths were raced in the prepared `c2_hangar` scenario, with both clients running it in one editor, each with one winner: the pilot seat (E pressed in both), the rear ramp (Ship Link), the C2's lift (call to the top deck), the C2's retrieval to the bay, and a C2 / Golem pad race. |
| An admission and exactly one terminal per request | **Pass.** Terminals are now counted by request id over the session's lifetime. Every admitted request was decided once (`granted + denied = admitted` for each client, asserted once nothing was queued or in flight) and none twice (0 duplicate terminals), with 0 busy, full or invalid. |
| A dropped acknowledgement and a retry return the same outcome without a second grant | **Pass.** A door's write (one atomic `UC_SET`) had its first admission dropped. The retry with the same id and payload returned the identical admission (`retried_same=1`), and the request has one terminal. An exact retry after the outcome returned the original admission and terminal. The door's epoch moved 0 → 1: one grant. |
| An old-epoch command after a handoff has no effect | **Pass.** After the seat handoff (A released at epoch 2, B claimed at 3), A's release, renewal and use under fence 1 were denied; B keeps the seat at epoch 3 with value 0, and flight control moved with it. An in-flight walking sample of the seated epoch was denied, a queued one dropped, and only the current-epoch sample (333 mm) applied. New in this round: a claim granted while its client stalled past the TTL, then taken by the other client, is delivered as **superseded** and never acted on. A door write superseded by a later opposing write is delivered as superseded with the latest value. |
| Both clients' UI and an observer agree | **Pass.** For each resource, both clients and an observer session on the same registrar saw the same holder and epoch. The losing client's Garage row reads "Out in another session" with `held_by`, and its prompt reads "Seat occupied". The losing client presented the winning ramp state and followed the winning lift target (`remote_lifts=1`). |
| The arbitration corpus on Windows and Arch | **Pass.** `scripts/check_determinism.ps1` exits 0 on the new rules digest (the lift kind and `Set`): every ordered line is equal on `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu` (Arch, WSL2), ending `PASS 8 cases 22 ticks`. |
| Existing seat, door, lift and Garage automation | See "Single player and the viewer". |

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
     placement search of `c2_hangar` (no free spot beside the C2), after the grants are granted: not N5b.
6. **P1, resource ids depending on local history.**
   - A ship's id is assigned once and kept (`ASCVehicle::GrantShipId`). The placer gives the instance its id before
     placement (`USCViewerSubsystem::SetPlacementShipId`): the Garage and a scenario give a fleet ship
     `FleetShipId(owner, entity)`. Without a placer the fallback is an ad hoc id fixed when first asked.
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
  - `SCGrants.h/.cpp`: the arbiter interface; the immediate and denying arbiters; ids assigned at placement.
  - `SCSeatRuntime`: claim, release, abandon and the cleanup handle.
  - `SCShipLinkDoors.cpp`: per-door queue of atomic writes, `FencedDoorPlay`, presentation.
  - `SCVehicleLifts.cpp` / `SCLiftCommands.cpp`: `LiftInput`.
  - `SCEnvironmentAccess.cpp`, `SCLightControl.cpp`, `SCEnvironment` (`OccupiedBounds`), and
    `SCViewerSubsystem.h` (`SetPlacementShipId`).
- **`game/Source/UnrealCitizen`.**
  - `Sim/UCGrantSubsystem.*`: the ucsim arbiter.
  - `Sim/UCGrantRpc.cpp`: `/grants/*` ([WP-H1](../../docs/work-packages/WP-H1-rpc-harness.md)).
  - `SCGarageSubsystem`: grants, commit fences, the occupant, identity.
  - `UCScenarioSubsystem`: the scenario ship's identity.
  - `Cargo/SCCargoDiscovery.cpp`: access waits for its grant.
- **`game/Source/UnrealCitizenEditor`.**
  - `UCGrantPIETests.cpp`: the Authority and Scenario tests.
  - `UCGrantReviewTests.cpp`: DelayedLatch, StalledDoorWriter, Abandon, FailClosed.

## Authority gate, arbiters (`UnrealCitizen.Grants.PIE.Authority`)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 2` (`out/n5b/r2-all`). It runs 30 tests per
run in fresh editor processes: the N1b `UnrealCitizen.Sim.*`, `SCBridge.Automation.*` and `UnrealCitizen.Grants.*`. Both
runs had 30/30 green, exit 0, and 26 toy sessions opened and closed.

```
UCGRANT_GATE race requests=6 admitted=6 terminals=6 granted=3 denied=3 winners seat=0 pad=1 garage=0 latency_ms min=7.46 max=15.39 loser_row="Out in another session"
UCGRANT_GATE actor=1 submitted=13 admitted=12 granted=7 denied=5 duplicate_terminals=0 dropped_acks=1 retried_same=1 renewals=1 stale_dropped=1 stale_denied=1 busy=0 full=0
UCGRANT_GATE actor=2 submitted=8 admitted=8 granted=6 denied=2 duplicate_terminals=0 dropped_acks=0 retried_same=0 renewals=2 stale_dropped=0 stale_denied=0 busy=0 full=0
```

Actor 1 submitted 13 and had 12 admitted. The one not admitted is the walking sample dropped from the queue under the
old pose epoch, by design. Its 12 admitted requests are 7 granted plus 5 denied.

The second run had the same counts and winners, with latency 22.6–22.9 ms. Latency is one registrar tick plus the next
latch of the `-nullrhi` editor, so it follows that run's frame pacing.

From `out/n5b/r2-all/run1.log`:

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

## Review cases (`UCGrantReviewTests.cpp`, the same runs)

```
UCGRANT_REVIEW delayed_latch a_granted_at=36 a_superseded=1 holder=2 epoch=3 a_pose_epoch=3
UCGRANT_OUTCOME actor=1 id=1 claim seat d7d7cbec842a378d epoch=0 granted=1 superseded=1 terminal_epoch=1 current_epoch=3 tick=36 holder=2 ms=10038.83
UCGRANT_REVIEW stalled_writer a_epoch=1 current_epoch=2 a_superseded=1 value=1 stale_denied=1
UCGRANT_REVIEW abandoned epoch=2 holder=0 callbacks=0
UCGRANT_REVIEW pie_stop answered=1 unknown=1 granted=0
UCGRANT_REVIEW fail_closed refusals=2 registrar=0 live_sessions=2
```

The FailClosed test expects the failure's error lines (`UCGRANT_SESSION open failed`, `UCGRANT_FAIL_CLOSED`,
`GRANTS_UNAVAILABLE`), because a real failure must surface as errors.

## Authority gate, real paths (`UnrealCitizen.Grants.PIE.Scenario`)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 1 -Filter UnrealCitizen.Grants.PIE.Scenario -Extra -Scenario=c2_hangar`
(`out/n5b/r2-scenario3`). Both PIE clients run the prepared `c2_hangar` scenario.

```
UCGRANT_GATE scenario actor=1 submitted=52 admitted=52 granted=51 denied=1 duplicate_terminals=0 pose=31 pose_granted=31 ... seats=2
UCGRANT_GATE scenario actor=2 submitted=13 admitted=13 granted=8 denied=5 duplicate_terminals=0 pose=4 pose_granted=4 ... seats=2
UCGRANT_GATE scenario seat_winner=0 pose_epoch=2 flight_epoch=1 loser_prompt="…Seat occupied" ramp.0="" ramp.1="Door in use" ramp_open=1 ramp_epoch=1 ship_id=5aed7251c35cfdb6 extra_id=437f51fdea7c99ef occupant=0 confirm_store=1 lift_holder=1 lift_epoch=1 remote_lifts=1 garage_winner=0 loser_row="Out in another session" pad_holder=2 golem_row="The bay is reserved in another session"
```

1. **Seat.** Both first persons pressed E at the pilot seat in one frame. One was granted (`SEAT_GRANTED … pose_epoch=2
   flight_epoch=1`), and the other was denied and stayed walking, prompt "Seat occupied". The winner stood up; the
   release was granted and the seat was free.
2. **Door.** Both ordered the rear ramp open in one frame through `OrderShipDoor`. One atomic write won (epoch +1,
   value open); the other answered "Door in use" and presented the granted state. Both ramps ended open.
3. **Identity.** The C2 is `5aed7251c35cfdb6` (the fleet ship's id) in both clients. It was unchanged after client 1
   spawned and removed an extra Golem (`437f51fdea7c99ef`) and changed the C2's owner and back.
4. **Bay occupant.** A Golem retrieval to the bay in client 0 answered `confirm_store` with occupant 0: the prepared
   C2.
5. **Lift.** Both clients called the C2's lift to the top deck in one frame. Actor 1 holds it (epoch 1, value 3). The
   other client's call was dropped and its lift followed the holder's target. Both reached the top deck, went idle,
   and the grant was released.
6. **Garage.** Each client stored its C2, then both retrieved it to the bay in one frame. Client 0 got the fleet grant
   and the pad; client 1 was denied both, and its row names the holder. Client 0's C2 was in its hangar.
7. **Pad.** Client 0 stored the C2. Client 1 then retrieved the C2 to the bay while client 0 retrieved the Golem to it.
   Both fleet grants were granted, the pad went to the first to ask (actor 2), the Golem retrieval was refused for the
   bay, and its fleet grant was released.

## Single player and the viewer

The repository's automation was run against the prepared `c2_hangar` scenario in `-game`, where the ucsim arbiter is
live and every exclusive action waits one round trip. It was also run against the viewer (no ucsim: the immediate
arbiter), with the C2 loaded from the archive into `hangar_xltop_001` and the camera in first person. Session scratch
drivers ran the scripts in the order below (`out/n5b/r2-game`, `out/n5b/r2-viewer`).

| Automation | UnrealCitizen (`-game`, ucsim) | Viewer (immediate) |
| --- | --- | --- |
| `viewer/scripts/rpc/c2-doors-reopen.ps1 -Cycles 3` (sensor door 14 and pad door 26, three cycles each) | **12/12 phases `PHASE_OK`**, every press and sensor open or close through `DOOR_GRANT … granted=1` | **12/12 `PHASE_OK`** |
| `viewer/scripts/rpc/c2-lift.ps1` (after `sc.FP.Noclip 0`; the doors script leaves noclip on) | **Pass**, all 13 steps, every press under the lift's grant | **Pass**, all 13 steps |
| `game/scripts/rpc/walk-spike.ps1 -Phases traversal` (WP-N4: door, lift, ladder, seat while the universe moves, and in the control) | **8/8 checks ok**, `failures: 0` | n/a (game only) |
| `game/scripts/rpc/ship-link.ps1 -RequireExterior -RequirePad -C2Cargo` | **PASS**: rear ramp closed and locked with the pad's locked render; a visitor's open refused; unlock then open; secure; light groups; owner egress; owner cargo unlock and relock of hold doors 0 and 4, now under door fences | n/a (Ship Link is the game's) |
| `game/scripts/rpc/garage.ps1 -BayEntity CRUS_Starlifter_C2 -FloorEntity DRAK_Golem -CheckAboard -SkipPaint` | Every step to the floor retrieval passes, including the **occupied-bay step** that failed in the first round. That step's retrieval to the bay answers `confirm_store` with the C2 as occupant (`GARAGE_BAY_CANDIDATE … placed_here=1 on_top=1`). The floor retrieval then fails in the placement search: "candidate limit reached: 60000 candidates (50547 in keep-out boxes …)". `c2_hangar`'s extra-large hangar has no free-floor spot for the Golem beside the C2, even with the scenario's cargo removed (`out/n5b/r2-garage`). The search runs after the grants are granted, and it fails the same way for the scenario test's grant-free `SpawnGarageFloorVehicle`. It is the free-floor placement, not N5b. | n/a |
| Pilot seat (`sc.FP.Teleport 3530 0 -162`, `sc.FP.AimAt`, E, E) | Prompt `E: Enter Pilot Seat`, `role=driver`, then `none` (in the traversal checks) | Prompt `E: Enter Pilot Seat`, `role=driver`, then `none` |

The grant counts of the game run (doors, lift, traversal, Ship Link, Garage and the scenario's play):
`submitted=783 admitted=783 granted=782 denied=1 duplicate_terminals=0 busy=1 renewals=35 renew_denied=0 lost=0 superseded=0 abandoned=0 unknown=0 pose_samples=641 pose_granted=641 seats_registered=4`.
The one busy submit was kept and admitted on the next frame.

Script changes from the accepted round trip of latency:
- `ship-link.ps1` reads the lock once no grant is pending.
- `garage.ps1` gains `-SkipPaint`: a prepared ship keeps the paint it was prepared with.
- `c2-doors-reopen.ps1` reads the ship's door (`sc.Doors.Pose <door> ship`).


## Lease renewal (provisional)

Recorded in the brief and the §4 register. The arbiter renews a held lease when 300 of its 600 TTL ticks are left,
every 5 s, keeping the fence. This covers seats, fleet ships, pads and lifts. A grant read after it expired is
superseded and never acted on. A stalled or closed client stops renewing and loses its leases 5–10 s later at expiry;
that is the N5a behaviour, measured by DelayedLatch.

## Pending

- Packaged builds (WP-N1's pending items) are made only on the owner's request. N5b adds nothing to package.
- A second cross-review round.
