# WP-N5 verification: fenced grants in Unreal (N5b)

Brief: [`docs/work-packages/WP-N5-fenced-grants.md`](../../docs/work-packages/WP-N5-fenced-grants.md), "N5b Unreal
contract". This is the **Authority** gate of `docs/04-persistent-universe.md` §6. The runs are from 2026-11-29 on the
development machine: Ryzen 9 9950X3D (32 threads) and RTX 4090, Windows 11. The editor is the SCViewer fork of UE 5.9
(`scviewer/5.9`), running the UnrealCitizen editor target. `ucsim.dll` is the release build from
`game/scripts/build_ucsim.ps1`. Its stamp reads
`rustc 1.100.0 x86_64-pc-windows-msvc release flags=-Ctarget-cpu=x86-64 features=none source=ff69d3d`.
The registrar delay is one tick (`uc.Grants.DelayTicks`).

## Verdict

| Gate item | Result |
| --- | --- |
| Exactly one winning grant per contested resource | **Pass.** Seat, pad and Garage retrieval were raced by two PIE clients through their arbiters (6 claims in one frame, 3 granted, 3 denied, one winner each). The same three were raced again through the real paths in the prepared `c2_hangar` scenario, with both clients running it in one editor: both first persons pressed E at the pilot seat, both Garages retrieved the C2 to the bay, and a C2 / Golem pad race. Each again had one winner. A Ship Link door race on the C2's rear ramp also had one winning write. |
| An admission and exactly one terminal per request | **Pass.** Every request was admitted (`UC_ACCEPTED`) and resolved `granted` or `denied` once. Over both PIE tests and both clients: 0 duplicate terminals, 0 busy, 0 full, 0 invalid. The one request without an admission was a walking sample, dropped before submission by design. |
| A dropped acknowledgement and a retry return the same outcome without a second grant | **Pass.** The first admission of a door write's claim was dropped. The retry, with the same id and payload, returned the identical admission (`retried_same=1`, `retried_differ=0`). The claim has one terminal. An exact retry after the outcome returned the original admission and terminal. The door's epoch moved 0 → 2, which is one claim and one release. |
| An old-epoch command after a handoff has no effect | **Pass.** A seat handoff (client A released at epoch 2, client B claimed at 3) was followed by A's release, renewal and use under fence 1. All three were denied, and the observer still saw B holding the seat at epoch 3 with value 0. Flight control moved with the seat. A walking sample in flight under the seated pose epoch was denied, one still queued under it was dropped, and only the current-epoch sample (333 mm) was applied. |
| Both clients' UI and an observer agree | **Pass.** For each resource, client A, client B and an observer session on the same registrar (actor 99) saw the same holder and epoch. The losing client's Garage row shows the C2 `Unavailable`, "Out in another session", held by the winner. The losing first person's prompt reads "Seat occupied". The losing client presented the winning ramp state (one remote door). |
| The arbitration corpus on Windows and Arch | **Pass.** `scripts/check_determinism.ps1` exits 0: every ordered line is equal on `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu` (Arch, WSL2), ending `PASS 8 cases 22 ticks`. |
| Existing seat, door, lift and Garage automation | See "Single player and the viewer" below. |

## What was built

- **`crates/uc-rules`, `crates/ucsim`.**
  - `Action::Renew` / `UC_RENEW`: the holder extends its lease by one TTL under its fence; a pilot seat renews its
    flight-control lease with it.
  - `Grants::add_seats` / `uc_registrar_seats`: seat mappings added after creation. The same mapping is idempotent; a
    conflicting batch is refused whole.
  - Several registrars per process, each named by its token.
  - `UcApi` is 296 bytes, with `UC_CAP_RENEW` and `UC_CAP_SEAT_CATALOG`; the ABI stays v2.
  - Tests: `uc-rules/tests/grants.rs` (`the_holder_renews_with_its_fence…`, `seats_registered_later_join_the_catalog…`)
    and `ucsim/tests/registrar.rs` (`independent_registrars_late_seats_and_renewal_through_the_abi`).
- **`plugins/SCBridge`.**
  - `SCGrants.h/.cpp`: the arbiter interface, the provider registry, the immediate arbiter and the persistent ids.
  - `SCSeatRuntime`: the `Claim` and `Release` phases, a lost lease, the prompt.
  - `SCShipLinkDoors.cpp`: `OrderShipDoor` through `Write`; secure-ship's pending close and its lock;
    `ApplyGrantedDoorState`.
  - `SCVehicle.h`: `GrantShipId`, `IsDoorGrantPending`.
  - `SCFirstPersonCharacter`: `GetSeatGrant`, `GetFocusedSeatId`, `IsSeatActive`.
- **`game/Source/UnrealCitizen`.**
  - `Sim/UCGrantSubsystem.*`: the ucsim arbiter.
  - `Sim/UCGrantRpc.cpp`: `/grants/*` ([WP-H1](../../docs/work-packages/WP-H1-rpc-harness.md)).
  - `SCGarageSubsystem`: retrieval and store on grants, rows.
  - Ship Link: `grant_pending`, *Requesting…*.
  - `Sim/UCGrantTests.cpp`.
- **`game/Source/UnrealCitizenEditor/Private/UCGrantPIETests.cpp`**: the gate. The N1b PIE tests now count a game
  instance's two sessions (toy and grant).

## Authority gate, arbiters (`UnrealCitizen.Grants.PIE.Authority`)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 2` (`out/n5b/tests-all`). This also runs the
N1b suite, so the second run follows an editor restart. Two standalone PIE clients on the Viewer map attach to one
registrar (`users=2`) as actors 1 and 2. The keys come from the production helpers: the C2's pilot seat
(`SeatId(ShipId("you:CRUS_Starlifter_C2:0"), "hardpoint_seat_pilot")`), the xltop hangar's pad, and the fleet C2
(`USCGarageSubsystem::FleetKey`, equal in both clients).

```
UCGRANT_GATE race requests=6 admitted=6 terminals=6 granted=3 denied=3 winners seat=0 pad=1 garage=0 latency_ms min=7.20 max=7.44 loser_row="Out in another session"
UCGRANT_GATE actor=1 submitted=15 admitted=14 granted=9 denied=5 duplicate_terminals=0 dropped_acks=1 retried_same=1 renewals=1 stale_dropped=1 stale_denied=1 busy=0 full=0
UCGRANT_GATE actor=2 submitted=8 admitted=8 granted=6 denied=2 duplicate_terminals=0 dropped_acks=0 retried_same=0 renewals=2 stale_dropped=0 stale_denied=0 busy=0 full=0
```

The order of the claims alternated (seat: A first; pad: B first; Garage: A first). The first admission won each time,
all decided at one sealed tick (admitted 36, due and effective 37). The request-to-outcome latency on the game thread
was one registrar tick of delay plus the next latch, which follows the `-nullrhi` editor's frame pacing. It was 7.2–7.4
ms and 6.4–7.0 ms in the two suite runs, and 23.3–23.7 ms in the rerun on the final build
(`out/n5b/tests-grants-final`). Every run had the same winners, counts and outcomes. The suite's two runs had 26/26
tests green each: the N1b `UnrealCitizen.Sim.*`, `SCBridge.Automation.*` and these. Each run opened and closed 18 toy
sessions, and the N1b lifetime counts now include each game instance's grant session.

From the log of the first run (`out/n5b/tests-grants1/run1.log`, the same test alone; abridged, with several requests
of one line joined by `/`):

```
UCGRANT_OUTCOME actor=1 id=1 claim seat   bb005167c2c7269f epoch=0 granted=1 terminal_epoch=1 tick=37 admitted=36 due=37 holder=1
UCGRANT_OUTCOME actor=2 id=1 claim seat   bb005167c2c7269f epoch=0 granted=0 terminal_epoch=1 tick=37 admitted=36 due=37 holder=1
UCGRANT_OUTCOME actor=2 id=2 claim pad    a295b2a106de93f4 epoch=0 granted=1 terminal_epoch=1 tick=37 holder=2
UCGRANT_OUTCOME actor=1 id=2 claim pad    a295b2a106de93f4 epoch=0 granted=0 terminal_epoch=1 tick=37 holder=2
UCGRANT_OUTCOME actor=1 id=3 claim garage 7013fd81da527ff8 epoch=0 granted=1 ...            ; actor=2 id=3 granted=0
UCGRANT_DROP_ACK actor=1 id=4 due=38
UCGRANT_RETRY actor=1 id=4 same_admission=1 tick=37 due=38
UCGRANT_OUTCOME actor=1 id=4/5/6 claim/use/release door a3dd46bbfa8b06cc granted=1 terminal_epoch=1/1/2 tick=38
UCGRANT_OUTCOME actor=1 id=7 release seat epoch=1 granted=1 terminal_epoch=2 tick=39
UCGRANT_OUTCOME actor=2 id=4 claim seat epoch=2 granted=1 terminal_epoch=3 tick=40
UCGRANT_OUTCOME actor=1 id=10/11/12 release/renew/use seat epoch=1 granted=0 terminal_epoch=3 tick=41 holder=2
UCGRANT_OUTCOME actor=2 id=6 renew seat epoch=3 granted=1 terminal_epoch=3 tick=54
UCGRANT_REGISTRAR destroyed token=1 code=ok
```

What the test asserts besides the table:
- **Seat grant.** The pilot seat's grant carries the flight-control fence (ship, epoch 1). The observer sees flight
  control held by the pilot. The winner's pose is seated on the ship's frame at pose epoch 2; the loser is still
  walking at epoch 1.
- **Renewal.** With the margin raised to 598 ticks for the test, the new holder renewed twice with the same holder and
  epoch and a later expiry. No renewal was denied.
- **End.** After the releases every holder is 0. After end PIE no session is left, and the registrar is destroyed.

## Authority gate, real paths (`UnrealCitizen.Grants.PIE.Scenario`)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 1 -Filter UnrealCitizen.Grants.PIE.Scenario -Extra -Scenario=c2_hangar`
(`out/n5b/tests-scenario3`, rerun on the final build: `out/n5b/tests-scenario-final`, the same outcomes). Both PIE
clients run the prepared `c2_hangar` scenario. Each registers the C2's two seats.
The pilot seat is `bb005167c2c7269f` in both, the same id as the first test's, derived from the scenario ship.

```
UCGRANT_GATE scenario actor=1 submitted=16 admitted=16 granted=15 denied=1 duplicate_terminals=0 pose=1 pose_granted=1 ... seats=2
UCGRANT_GATE scenario actor=2 submitted=12 admitted=12 granted=6 denied=6 duplicate_terminals=0 pose=2 pose_granted=2 remote_doors=1 seats=2
UCGRANT_GATE scenario seat_winner=0 pose_epoch=2 flight_epoch=1 loser_prompt="…Seat occupied" ramp.0="" ramp.1="Door in use" ramp_open=1 ramp_epoch=2 remote_doors=1 garage_winner=0 loser_row="Out in another session" pad_holder=2 golem_row="The bay is reserved in another session"
```

1. **Seat.** Both first persons were teleported to the pilot seat's access point and aimed at it. Both focused the
   same seat id. `Interact` was called on both in one frame. Both claims went in the same frame:
   ```
   SEAT_CLAIM route=PilotSeatEnter seat=bb005167c2c7269f pilot=1   (both)
   SEAT_GRANTED … epoch=1 tick=1651 pose_epoch=2 flight_ship=65afccfb323a2db2 flight_epoch=1
   SEAT_DENIED … holder=1 epoch=1 tick=1651
   ```
   - The winner entered and reached the driver role. The observer sees it holding the seat and flight control.
   - The loser stayed walking, and its prompt reads "Seat occupied".
   - The winner stood up: `SEAT_RELEASED granted=1 epoch=2 pose_epoch=3`, then `SEAT_STATE state=Walking`. The seat
     was free afterwards.
2. **Door.** Both clients ordered the C2's rear ramp open through `OrderShipDoor` in one frame. Each order answered ""
   and waited for its grant.
   - One write won (`DOOR_GRANT granted=1`); the other answered "Door in use".
   - The observer shows the ramp at epoch 2, which is one write, with the open value.
   - The losing client presented the granted state: `DOOR_REMOTE door=0 open=1 label="Rear ramp"`. Both clients
     ended with the ramp open.
3. **Garage.**
   - Each client stored its C2, one after the other. The scenario ship's fleet grant was claimed for the store and
     released after it.
   - Both then retrieved the C2 to the bay in one frame. Client 0 got the fleet grant and the pad. Client 1 was
     denied both ("This ship is out in another session"), and its row names the holder (`held_by`).
   - The winner's C2 was in its hangar 3 s later.
4. **Pad.** The winner stored the C2, which released the fleet grant and the pad.
   - Client 1 then retrieved the C2 to the bay while client 0 retrieved the Golem to it.
   - Both fleet grants were granted, and the pad went to the first to ask (client 1).
   - Client 0's Golem retrieval was refused "The bay is reserved in another session", and its Golem fleet grant was
     released.

## Single player and the viewer

The existing RPC automation was run against the prepared `c2_hangar` scenario in `-game`, where the ucsim arbiter is
live and every exclusive action waits one round trip. It was also run against the viewer (no ucsim: the immediate
arbiter), with the C2 loaded from the archive into `hangar_xltop_001` and the camera in first person. The drivers are
session scratch scripts. Each runs the repository's scripts in the order below.

| Automation | UnrealCitizen (`-game`, ucsim) | Viewer (immediate) |
| --- | --- | --- |
| `viewer/scripts/rpc/c2-doors-reopen.ps1 -Cycles 3`, pad door (`crus starlifter door component 4m`) | **6/6 phases `PHASE_OK`**: clip start, play to the end, audio, end state. Each press went through `DOOR_GRANT … granted=1`. | **6/6 `PHASE_OK`** |
| same script, sensor door (`CRUS Starlifter CircleDoor`, door 14) | The door opened on each of the three entries and closed on each exit: 3 `Open` and 3 `Close` clip starts, each after `DOOR_GRANT … granted=1`. The script reports `PHASE_FAIL` because its pose probe reads the first `DOOR_POSE index=14` line, which is the hangar's own door 14 (`elev_ht_cargo_pad_xl`). | Same as the game, with the same fixture artifact: 3 opens and 3 closes, `PHASE_FAIL` on the hangar's door 14. |
| `viewer/scripts/rpc/c2-lift.ps1` (after `sc.FP.Noclip 0`; the doors script leaves noclip on) | **Pass**, all 13 steps | **Pass**, all 13 steps |
| `game/scripts/rpc/walk-spike.ps1 -Phases traversal` (WP-N4: door, lift, ladder, seat while the universe moves, and in the control) | **8/8 checks ok**, `failures: 0` | n/a (game only) |
| `game/scripts/rpc/ship-link.ps1 -RequireExterior -RequirePad -C2Cargo` | **PASS**: rear ramp closed and locked with the pad's locked render; a visitor's open refused (`Locked`); unlock then open (queued on one door); secure; light groups; owner egress; owner cargo unlock and relock (doors 0 and 4) | n/a (Ship Link is the game's) |
| `game/scripts/rpc/garage.ps1 -BayEntity CRUS_Starlifter_C2 -FloorEntity DRAK_Golem -CheckAboard -SkipPaint` | Primary lifecycle passes: the store is refused while aboard; the store claims the scenario C2's fleet grant first; the retrieval to the bay goes through the fleet and pad grants and reaches `In hangar`. The next step fails: an occupied bay should ask for `confirm_store`. See below. | n/a |
| Pilot seat (`sc.FP.Teleport 3530 0 -162`, `sc.FP.AimAt`, E, E) | Prompt `E: Enter Pilot Seat`, `role=driver`, then `none` (in the traversal checks) | Prompt `E: Enter Pilot Seat`, `role=driver`, then `none` |

The grant counts of one game run (ship-link, garage and the scenario's play):
`submitted=274 admitted=274 granted=274 denied=0 duplicate_terminals=0 busy=1 renewals=66 renew_denied=0 lost=0 pose_samples=171 pose_granted=171 seats_registered=4`.
The one busy submit was kept and admitted on the next frame.

**Two changes to the scripts**, both from the accepted round trip of latency:
- `ship-link.ps1` read the lock in the call after ordering it. It now reads it once no grant is pending.
- `garage.ps1` gains `-SkipPaint`. A prepared ship keeps the paint it was prepared with (`ASCVehicle::SetPaint` refuses
  a cooked vehicle), so its paint step fails on any prepared scenario, before and after N5b.

The first run also showed a real ordering problem, fixed in this PR. Ship Link's *unlock* followed at once by *open* was
refused as `Locked`, because the open was checked while the unlock was still waiting for its grant. Orders for one door
are now decided in order: an order behind a pending one is checked and written once the earlier ones are decided.

**Not caused by N5b: the bay occupant of a prepared scenario.**
- The occupied-bay check (`FSCEnvironment::SolidBounds` of each vehicle against the elevator's top, ±1 m) is the
  pre-N5b code, unchanged. N5b runs it first as a dry run.
- On `c2_hangar` it does not see the prepared C2 standing on the bay. A Golem retrieval to the bay at scenario start
  answered `grant_pending` instead of `confirm_store`.
- It does see an extra instance spawned on the bay. With the Golem placed there, the C2's retrieval was refused with
  "Store the ship occupying the bay first".
- So the prepared primary ship's bounds do not meet the check's height test. This is left for the Garage owner.

## Lease renewal (provisional)

Recorded in the brief and the §4 register. The arbiter renews a held lease when 300 of its 600 TTL ticks are left,
every 5 s, keeping the fence. In the single-player run above, 66 renewals, none denied, kept the C2's and the Golem's
fleet and pad grants and the seats across about ten minutes of play. The gate test renews with the margin raised to 598
ticks to see it within seconds. A stalled or closed client stops renewing and loses its leases 5–10 s later at expiry.
That loss is the N5a behaviour.

## Pending

- Packaged builds (the Lifetime and Replay pending items of WP-N1) are made only on the owner's request. N5b adds
  nothing to package.
- Cross-review by Codex (AGENTS.md working rules).
