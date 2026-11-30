# WP-N1 verification: ucsim in the UnrealCitizen game (N1b)

Brief: [`docs/work-packages/WP-N1-sim-host-session-abi.md`](../../docs/work-packages/WP-N1-sim-host-session-abi.md), "N1b
Unreal contract". These are the Scheduling, Lifetime and Replay gates of `docs/04-persistent-universe.md` §6. The runs
are from 2026-11-29 on the development machine: Ryzen 9 9950X3D (32 threads) and RTX 4090, Windows 11. The editor is the
SCViewer fork of UE 5.9 (`scviewer/5.9` at `393c8a0688`), running the UnrealCitizen editor target, D3D12 SM6, 1920×1080
rendered off screen (agent mode). `ucsim.dll` is the release build from `game/scripts/build_ucsim.ps1`. Its stamp reads
`rustc 1.100.0 x86_64-pc-windows-msvc release flags=-Ctarget-cpu=x86-64 features=none source=fadacbf`.

Three cross-reviews preceded these numbers: two by Codex Terra (`out/review/n1b-terra.md`, `n1b-terra-r2.md`) and a third
by Codex Astra (`n1b-astra-r3.md`), each "merge after fixes". "Review fixes" lists all three rounds.
- The scheduling and corpus numbers are from the run after the second review's fixes (`out/n1b/scheduling-c2-review2`,
  `corpus-review2`); the third round's fixes do not touch the gate's workload.
- The automation tests are from the run after the third round's fixes (`out/n1b/tests-review3`).
- The `-game` lifetime runs and the travel-only control are from the run after the first review
  (`lifetime-game-review`, `lifetime-game-travel-only`); later fixes do not touch session lifetime.

Earlier runs agree within run-to-run noise (`scheduling-c2`, `scheduling-c2-review`, `tests-final`, `tests-review`).

## Verdict

| Gate | Result |
| --- | --- |
| **Scheduling** (rendered `c2_hangar`) | **Pass.** Twenty-nine 100 ms and twenty-seven 250 ms game-thread-only stalls ran; each phase scheduled 30, and the last fell after its 60.5 s window. Every tick ran: 3,633, 3,631 and 3,632 per phase. Tick lateness against the scheduler's own deadlines was 0.72 ms p99 at most and 2.31 ms max. The 20 Hz loopback sender made 1,211 sends per phase, with intervals of 50.64 ms p99 and 51.05 ms max, and dropped none. The game-thread bridge cost 0.032 ms p99 and 0.31 ms max. No receipt was lost or duplicated, no view was torn, there were no resyncs, no late admission needed retargeting, and the scheduler discarded no debt. |
| **Lifetime**, editor half | **Pass.** Coverage: three rounds of PIE with map travel and end PIE; two PIE clients in one process, with separate sessions and per-client console routing; a restart after injected busy submits; busy batches near the history's capacity and at the admission limit; a receipt lost across a publication-history gap; two editor processes; ten session restarts with travel in `-game`; and 40 create/destroy cycles. After each, no session or ucsim thread survived. There was no cross-session state and no torn view. Thread counts and memory high-water marks are recorded below. |
| **Lifetime**, packaged half | **Pass (Development and Shipping).** One packaged Development build of `c2_hangar` (owner request, 2026-11-30): ten session restarts, each with a travel there and back, then `/quit`. Every round had two live sessions (the game instance's sim session and its WP-N5b grant session) and four ucsim workers, no torn view and no terminal error; eleven sim sessions and one grant session opened and closed; exit 0; no rooted object at any world teardown. A separate run travels while the scenario's ship is still loading: the load ends `Cancelled` and three more rounds pass. Packaging found three defects, fixed in the Phase 0 close (below). Shipping (a Shipping package of `c2_hangar`, owner request, 2026-11-30; no RPC, so the check reads the log): three launches, each with the scenario running and both sessions open with the library loaded (`code=ok`), then closed by closing the window; exit 0; each log closes one sim and one grant session, the last close reporting no live session and no ucsim worker (below). |
| **Replay**, DLL half (editor target) | **Pass.** The WP-N2/N5 corpus through `ucsim.dll` in the game matches uc-bot's Windows output in all 24 compared lines. These are the identities line, 22 tick witnesses (three toy logs and five arbitration traces) and the `PASS 8 cases 22 ticks` line. The negative control is detected at tick 2. `check_determinism.ps1` shows Windows equal to Arch on this branch. |
| **Replay**, packaged | **Pass.** `/sim/corpus` in the packaged Development game matches uc-bot's Windows output in all 24 compared lines (DLL `source=b778dd5`), on the first package and again on the final one; the negative control is detected at tick 2. |

## What was built

- `game/Source/ThirdParty/UcSimLib`: the external module. It holds the staged `ucsim.h` (checked by
  `build_ucsim.ps1 -CheckHeader`) and `lib/Win64` (gitignored). UBT copies the DLL, `ucsim.build.txt` and
  `ucsim-corpus/*.json` (from `crates/uc-conformance/corpus`) beside the game binaries. The `UnrealCitizen` runtime
  module links it. The viewer never loads it: the viewer log has no `UCSIM_` line.
- `plugins/SCBridge`:
  - `SCSimTickHooks.h/.cpp`: a hook registry and per-world latch and sample tick functions. No game dependency.
  - `SCViewerAutomation`: the `sc.*` commands as one process-wide, refcounted set, routed per invocation.
- `game/Source/UnrealCitizen/{Public,Private}/Sim/`:
  - `FUCSimSession`: handle owner, buffer growth, busy retries, session clock.
  - `UUCSimSubsystem`: one live session per game instance, latch, sample, targets from `uc_schedule`, metrics, input
    driver, stalls.
  - `FUCSimRequests`: one bounded request history.
  - `AUCSimDebugActor`: display-time interpolation.
  - `UCSimCorpus`: the DLL corpus runner.
  - `UCSimRpc`: the `/sim/*` routes ([WP-H1](../../docs/work-packages/WP-H1-rpc-harness.md)).
  - Automation tests.
- `game/Source/UnrealCitizenEditor/Private/UCSimPIETests.cpp`: the PIE tests, with an order probe character.
- `crates/ucsim`:
  - Live waits use the high-resolution timer (see Scheduling).
  - `uc_schedule`: the scheduler's own timeline (N1b note in the brief).
  - The deterministic crates are unchanged.

## Review fixes (Terra, PR #83)

1. **P1, targets after a suspension.** The scheduler discards wall-clock debt after four catch-up ticks, so an
   elapsed-time target ran ahead of the simulation.
   - **ABI.** `uc_schedule` is appended to the function table with `UC_CAP_SCHEDULE`; ABI v2 is kept, `UcApi` is 288
     bytes and `UcSchedule` 72. It reports the sealed tick, the first admissible tick and its deadline, and the
     tick-to-time origin since the last debt reset. The scheduler writes these with the host lock held.
   - **Game.** Targets come from it: the next tick, or the one after when that tick's deadline is within 1.5 ms. A late
     admission (the race) is retargeted once to the tick after the sealed one it reports. Tick lateness and apply lead
     use the scheduler's deadline for the tick.
   - **Rust tests.**
     - `schedule_tests::a_suspension_restarts_the_timeline_and_the_reported_next_tick_applies_on_time`: a 400 ms
       suspension counts one debt reset. The elapsed-time target is 10+ ticks ahead and its thrust expires (`UC_STALE`).
       The reported tick applies within 250 ms.
     - `a_late_admission_names_the_sealed_tick_to_retarget_from`.
     - `offline_schedule_reports_the_next_tick_without_deadlines`.
   - **UE test:** `UnrealCitizen.Sim.Session.Schedule`.
2. **P2, restart with a kept batch.**
   - Open and Close discard a batch kept after busy submits.
   - Each open is a new generation, and a deferred `/sim/wait` fails if the generation changes.
   - `UnrealCitizen.Sim.PIE.RestartAfterBusy` keeps a batch of 5 through injected busy submits and restarts (generation
     1 → 2, batch discarded). The new session's requests 1..30 are then accepted and applied, with no duplicate
     admission and no unknown receipt.
3. **P2, console routing.**
   - The `sc.*` commands are one process-wide set, registered by the first automation user and kept while any lives.
   - Each invocation resolves its viewer: the world the console ran it in, else the game viewport's, else the newest
     live viewer.
   - `SCBridge.Automation.CommandOwnership`: when the first owner ends, the commands stay and act on the remaining user;
     the last user unregisters them.
   - `UnrealCitizen.Sim.PIE.ConsoleRouting`: with two clients, `sc.Camera` changes only the invoking client's viewer, in
     both directions, and the commands are gone after end PIE.
   - The viewer alone (`-game`) still runs them: `sc.Camera fly` → Fly, `sc.Camera orbit` → Orbit, and `sc.FP.Where`
     logs its line.
4. **P2, unbounded request history.**
   - `FUCSimRequests` is one policy for the driver's batches and `/sim/submit`: 8,192 requests, oldest resolved first,
     unresolved never dropped.
   - A history full of unresolved requests returns `history_full`.
   - `UnrealCitizen.Sim.RequestRetention` covers it. In the gate run it held 6,376-7,237 requests while 10,337 driver
     samples went through.
5. **P2, the deadline test.**
   - `live_deadlines_do_not_follow_the_system_timer_resolution` now asserts at least 120 ticks and 40 send intervals,
     and compares medians: under 4 ms tick lateness and under 2 ms send error.
   - With `park_timeout` restored it fails at 8.18 ms and 3.56 ms medians; with the fix it measured 0.29 ms and 0.18 ms.
   - The worst-case check is a separate `#[ignore]` measurement, `live_deadline_extremes_on_an_idle_machine`: 0.80 ms
     tick and 0.49 ms send error over 5 s.
6. **P3, this record.**
   - Stall counts are now stated as run.
   - The memory growth was checked with a travel-only control (below).
   - Latch and end-of-frame times are labelled as display proxies.

## Review fixes, second round (Terra, `out/review/n1b-terra-r2.md`)

Terra confirmed four of the six first-round fixes (restart, console routing, the deadline test, this record) and found
four new problems in the other two.

1. **P2, a mixed batch turns a retried late command into a duplicate.** Submitted as one batch, an older late command
   and a newer admissible command of the same actor let the newer one raise the actor's watermark first.
   - Commands are now submitted one call each, in array order (`FUCSimSession::SubmitInOrder`). A late command is
     retargeted (at most twice) and admitted before any later one.
   - `UnrealCitizen.Sim.Session.OrderedSubmit` (offline, three ticks sealed). A command for tick 1 followed by one for
     tick 10 shows the problem in the one-batch control: late, accepted, then `UC_DUPLICATE` on the retry. The ordered
     submit admits both: the first retargeted to tick 4, one retarget, nothing pending after both apply.
2. **P2, admitted commands without a history slot, and batches past the ABI limit.**
   - A queued driver sample reserves its history slot when it is queued (`FUCSimRequests::MakeRoom(N)`), and
     `/sim/submit` counts the queue too.
   - A batch kept by busy submits stops at `UC_QUEUE_CAPACITY` (128); further samples count as `batch_full`.
   - `UnrealCitizen.Sim.RequestReserve`.
   - `UnrealCitizen.Sim.PIE.BusyNearCapacity`:
     - With capacity 6 and a second of busy submits, the batch stops at the history's room and refusals count as
       `history_full`. After the release it is admitted and resolved with no unknown receipt, and the history stays
       within 6.
     - A long busy run with room to spare stops at exactly 128 (`batch_full` counted). Its release retargets all 128
       late commands (`UCSIM_BUSY retargeted=128`); they are then refused as stale samples at admission. Still no
       unknown receipt and no torn view.
3. **P2, receipts lost on a resync never resolve.**
   - On `UC_RESYNC`, a request is resolved as `outcome_unknown` when it was admitted, has no terminal, and the
     baseline has passed its target tick. It is counted and can be evicted. `/sim/wait` answers `ok: false` with
     `terminal: outcome_unknown`, and the gate counts it as lost.
   - `UnrealCitizen.Sim.PIE.ResyncLostReceipt`: a thrust is submitted and the game thread then stalls for 700 ms
     (about 42 ticks against 32 retained publications). The reader resynchronises, the request resolves as
     `outcome_unknown` (counted once, evictable), and the baseline shows the thrust applied.
4. **P3, the `uc_schedule` documentation.** `next_deadline_ns` is now described as the scheduled sealing time.
   `UC_LATE` depends on the tick actually sealed, which a delayed scheduler can leave open past that time. Both header
   copies were regenerated and checked.

## Review fixes, third round (Astra, `out/review/n1b-astra-r3.md`)

Astra confirmed second-round fixes 2 and 4. It found that fixes 1 and 3 were partial, and raised six findings, listed
below. The scheduling numbers in the Scheduling section were measured before these fixes. None of them changes the gate's workload: the
gate submits only driver samples, with no RPC submission, no restart and no waiter during it.

1. **P2, an RPC overtaking a retained driver sample.** While an actor has an older command kept from a busy frame,
   `/sim/submit` for that actor answers `UC_BUSY` and takes no id. The kept command is then admitted first.
   - Test: `UnrealCitizen.Sim.PIE.RpcBehindRetainedSample`.
     - Behind a kept sample, the RPC for actor 1 is busy and takes no id; actor 2 goes ahead.
     - After the release, actor 1's RPC is admitted, with no duplicate admission.
2. **P2, a receipt before the first latch.** The first read of a session uses a fresh cursor and gets the latest
   baseline, so it reconciles like a resync. An admitted request whose target that baseline has passed resolves as
   `outcome_unknown`.
   - Test: `UnrealCitizen.Sim.PIE.SubmitBeforeFirstLatch`.
     - The test restarts, submits, and stalls 100 ms before the first latch.
     - The request resolves as `outcome_unknown`, with no resync; the baseline shows the thrust.
3. **P2, a waiter losing its record to eviction.** `/sim/wait` pins its request (`FUCSimRequest::Waiters`) until it
   answers, and eviction skips pinned records.
   - Test: `UnrealCitizen.Sim.RequestPinned`. The pinned oldest record is kept and the next oldest resolved one goes.
   - Test: `UnrealCitizen.Sim.PIE.PinnedWaitSurvivesEviction`. With capacity 3, six more requests resolve after a
     pinned one, and the history stays within 3. The pinned request keeps its `applied` outcome, and an unpinned older
     one is evicted.
4. **P3, RPC bridge timing.** `/sim/submit`'s timer now starts before the history reservation and covers every return,
   including `history_full` and `busy`.
5. **P3, completion claims.** The scheduling counts now report the receipts resolved at each phase snapshot, one fewer
   than the samples in each phase, with one in flight at the boundary.
6. **P3, the WP-H1 row.** A late default target is retargeted at most twice, before any later command of its actor.

## Scheduling

`powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-scheduling.ps1 -Seconds 60 -Scenario c2_hangar`
(`out/n1b/scheduling-c2-review2`: `scheduling.json`, `table.txt`, `cpu.txt`, `driver.log`).

- **Scene.** The prepared Crusader C2 in its hangar settled after 53.7 s and was rendered with Lumen HWRT, VSM and DLAA,
  with the debug view on.
- **Load.** Each phase ran 60.5 s. The input driver submitted one thrust sample per tick for body 1. Each sample was taken
  at the frame's `TG_PrePhysics` latch and submitted at its `TG_PostPhysics` sample. Its target came from `uc_schedule`.
- **Stalls.** `FPlatformProcess::SleepNoStats` on the core ticker, so only the game thread stalls; the render thread and
  the session workers keep running. 30 were scheduled per phase, every 2 s, and 29 and 27 ran inside the windows.
- **Machine load.** 34 % CPU at most (`cpu.txt`).

**Tick lateness** is a publication's time minus the scheduler's deadline for its tick (the `uc_schedule` timeline that
covered it). **Latch** and **end of frame** are display proxies on the game thread: the time the latch copied the
publication, and the end of the game-thread frame that latched it. They are not measured presentation on screen.

| Series (ms) | Phase | p50 | p95 | p99 | max |
| --- | --- | ---: | ---: | ---: | ---: |
| Tick lateness (publication − scheduler deadline) | no stall | 0.295 | 0.533 | 0.701 | 2.310 |
| | 100 ms stalls | 0.294 | 0.533 | 0.723 | 1.223 |
| | 250 ms stalls | 0.295 | 0.532 | 0.716 | 1.161 |
| Loopback send interval | no stall | 50.004 | 50.386 | 50.595 | 50.965 |
| | 100 ms stalls | 49.999 | 50.381 | 50.564 | 51.051 |
| | 250 ms stalls | 49.996 | 50.408 | 50.635 | 51.029 |
| Game-thread bridge per frame (latch + sample + RPC submits) | no stall | 0.015 | 0.025 | **0.032** | 0.259 |
| | 100 ms stalls | 0.015 | 0.025 | **0.031** | 0.163 |
| | 250 ms stalls | 0.015 | 0.025 | **0.032** | 0.311 |
| Frame time | no stall | 8.887 | 9.786 | 10.607 | 21.973 |
| | 100 ms stalls | 8.892 | 9.845 | 10.935 | 111.340 |
| | 250 ms stalls | 8.904 | 9.837 | 10.998 | 261.623 |
| Input sample → admission | no stall | 1.393 | 1.741 | 2.014 | 2.746 |
| | 100 / 250 ms stalls | 1.382 / 1.378 | 1.721 / 1.731 | 1.940 / 1.966 | 2.648 / 2.596 |
| Input sample → publication (apply tick) | no stall | 15.393 | 19.407 | 19.920 | 20.402 |
| | 100 / 250 ms stalls | 15.438 / 15.400 | 19.412 / 19.412 | 19.864 / 19.947 | 20.645 / 20.658 |
| Input sample → latch (display proxy) | no stall | 17.940 | 26.928 | 27.725 | 32.530 |
| | 100 / 250 ms stalls | 17.945 / 17.967 | 26.983 / 27.040 | 108.972 / 257.102 | 129.897 / 278.278 |
| Input sample → end of that frame (display proxy) | no stall | 26.585 | 35.542 | 36.515 | 41.238 |
| | 100 / 250 ms stalls | 26.592 / 26.635 | 35.697 / 35.816 | 117.191 / 273.894 | 137.839 / 287.796 |
| Measured stall | 100 / 250 ms | 100.310 / 250.650 | | | 101.062 / 251.092 |

**Counts per phase:**
- 3,633, 3,631 and 3,632 publications and new ticks, with 0 resyncs, serial gaps and torn views.
- 1,211 sends, 0 dropped.
- 3,631, 3,471 and 3,237 driver samples, all accepted. At the phase snapshot 3,630, 3,470 and 3,236 had their terminal receipt (applied, none twice); the one left in each phase was in flight at the boundary (its target tick was after the snapshot). The phases are not drained before the snapshot.
- 0 lost, 0 duplicate terminals, 0 unknown receipts, 0 outcome-unknown.
- 0 busy submits, 0 retargeted late admissions, 0 history-full, 0 batch-full, 0 debt resets.
- Busy reads: 7, 5 and 5 frames, each read on the next frame.
- The history held 3,765-7,237 requests.

The input-to-publication latency is set by the Rust tick. The display-proxy latencies include the stall: a sample taken
just before a stall is applied on time and latched in the first frame after it, which the 100 ms phase's p99 reflects.
**The bridge cost of 0.032 ms p99 is well inside the 1 ms budget.**

**A timer finding, fixed in this PR.** The first runs had bursts of tick lateness up to 21.6 ms and send intervals of
25-76 ms, lasting a few seconds and unrelated to the stalls (`out/n1b/sched-smoke3`: p99 19.1 ms, `late_ticks` and
`stall_windows`).
- **Cause.** The scheduler and sender waited with `thread::park_timeout`, which follows the process's system timer
  resolution: 15.6 ms on Windows unless a process raises it. UE raises it (`timeBeginPeriod(1)`), but Windows 11 ignores
  the request of a process whose window is hidden or minimized, as in agent mode.
- **Fix.** `wait()` now sleeps in slices of at most 4 ms with `std::thread::sleep` (a high-resolution waitable timer on
  Windows), checking for stop between slices. Review fix 5 has the regression test.
- **Under contention.** A run without a scenario saturated all 32 hardware threads with the uncooked editor's own startup
  work for about 30 s (`out/n1b/sched-smoke5`, `cpu.txt`). p99 tick lateness was 1.68, 1.01 and 0.60 ms in its three
  phases, with single ticks up to 14 ms late, and every tick and send happened. Raising the session threads' priority
  is an option for Phase 2 if contended play needs it.

## Lifetime (editor half)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 2` (`out/n1b/tests-review3`) runs
`UnrealCitizen.Sim.*` and `SCBridge.Automation.*` twice in fresh `UnrealEditor-Cmd -nullrhi` processes, so the second run
follows an editor restart. Both runs had 22/22 tests Success and exit 0, with 16 subsystem sessions opened and 16 closed.

| Test | What it checks | Recorded (run 1 / run 2) |
| --- | --- | --- |
| `Sim.Api` | ABI v2 table (288 bytes, `UC_CAP_SCHEDULE` required), capabilities, major 1 refused, incompatible rules digest refused at creation | |
| `Sim.Session.Live` | the scheduler ticks on its own, the clock estimate is within 5 ms of `uc_status`, ten successive publications (serial +1, tick +1), a thrust admitted and applied at its tick, two workers before destroy and none after | |
| `Sim.Session.Schedule` | next tick = sealed + 1, deadline on the reported origin, a command for the reported tick admitted; offline reports no deadline | |
| `Sim.Session.Repeated` | 40 live create / stop / stop / destroy cycles: a new epoch each time, no surviving worker | threads 107 → 107 in both runs; ucsim 0 → 0; used 3,214.6 / 3,219.4 MB, high-water unchanged |
| `Sim.Session.ReadBuffers` | the first read grows empty buffers; claims make granted / denied receipts; `UC_NO_DATA` when caught up; a foreign cursor and an expired cursor resynchronise to the latest baseline | |
| `Sim.RequestRetention` | bounded at capacity, oldest resolved evicted, unresolved kept, full of unresolved refuses | |
| `Sim.RequestReserve` | second-round fix 2 | |
| `Sim.Session.OrderedSubmit` | second-round fix 1 | |
| `Sim.Corpus` | the corpus through the DLL (below), sessions released | |
| `Sim.Interpolation` | bracketing, before the oldest, hold after the newest | |
| `Sim.PIE.TickOrder` | the PIE world has the hook subsystem. A spawned character is bound as it spawns: its tick and its movement depend on the latch, and the sample depends on its tick, movement and post-physics movement. Over 30 frames: latch < character tick < sample in each | movers bound 2 |
| `Sim.PIE.Lifetime` | 3 × (start PIE → session ticking → `OpenLevel` to `Viewer_Space` → same epoch, hooks in the new world, no torn view → end PIE → 0 sessions, 0 ucsim threads) | ucsim threads 0 → 2 → 0 each round; process threads 113-114 during and 111 after each round (it runs after the two-client tests, whose second window left about 30 engine threads); 0 resyncs across travel; peak unchanged at 11.8 / 11.9 GB from those tests |
| `Sim.PIE.RestartAfterBusy` | Review fix 2 | kept 5, generation 1 → 2 |
| `Sim.PIE.TwoClients` | two standalone PIE clients in one process have separate game instances, handles and epochs, and four workers. A +500 mm/s thrust on client A gives A's body 1 560 mm/s; B's stays at 60 mm/s and B never sees A's request. End PIE leaves 0 sessions and 0 ucsim threads | epochs 15, 16; threads 116 during, 109 after end (the second PIE window's engine threads); peak 11.8 / 11.9 GB, taken by the second viewer instance (not isolated) |
| `Sim.PIE.ConsoleRouting` | Review fix 3 | |
| `SCBridge.Automation.CommandOwnership` | Review fix 3 | |
| `Sim.PIE.BusyNearCapacity` | second-round fix 2 | retargeted 128; dispositions stale 128, accepted 31 / 30, applied 30 / 29 |
| `Sim.PIE.ResyncLostReceipt` | second-round fix 3 | |
| `Sim.RequestPinned` | third-round fix 3 | |
| `Sim.PIE.PinnedWaitSurvivesEviction` | third-round fix 3 | |
| `Sim.PIE.RpcBehindRetainedSample` | third-round fix 1 | |
| `Sim.PIE.SubmitBeforeFirstLatch` | third-round fix 2 | |

`powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-lifetime.ps1 -Cycles 10` (`out/n1b/lifetime-game-review`)
runs in `-game`, the editor target. It runs ten rounds of `/sim/restart`, each followed by travel to `Viewer_Space` and
back.
- **Sessions.** Every round had one live session with two workers and a new epoch (2-11), kept across both travels.
- **Views.** No torn views and no terminal error. Two resyncs in round 8: a travel hitch outran the 32-publication history,
  and the reader recovered with the latest baseline as designed.
- **Threads.** Process threads stayed at 133-134; ucsim threads were 2 during play and 0 after quit.
- **Quit.** `/quit` exited 0, with 11 sessions opened and 11 closed.

**Memory, with a travel-only control.** Used memory rose from 5.5 to 12.8 GB over the travels and settled at 9.5-10.0 GB.
The control `sim-lifetime.ps1 -Cycles 10 -NoRestart` (`out/n1b/lifetime-game-travel-only`) makes the same travels with
one session throughout. It shows the same curve: 5.4 → 13.1 GB, settling at 9.1-9.9 GB, with peaks of 13.0 and 13.2 GB.
The growth therefore follows the travels, not the session restarts, and 40 session cycles alone leave memory flat
(`Sim.Session.Repeated`). What in the travels allocates it (the maps' uncooked content, streaming, GC timing) was not
isolated; that is outside ucsim.

**Found and fixed in this PR (shared plugin).** The first two-client run crashed at end PIE in
`USCViewerSubsystem::Deinitialize`. `FSCViewerAutomation` registered its `sc.*` console commands for every game instance.
The second instance received the first one's objects and unregistered them after they had been deleted (an access
violation in `FConsoleManager::UnregisterConsoleObject`). Registration is now process-wide and routed per invocation
(Review fix 3).

## Replay (DLL half)

`powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-corpus.ps1` (`out/n1b/corpus-review2/corpus.json`)
builds uc-bot as `check_determinism.ps1` does (locked, no default features, `x86_64-pc-windows-msvc`,
`-Ctarget-cpu=x86-64`, dev profile). It then starts the game and compares `/sim/corpus` with uc-bot's stdout line for
line. The DLL is the release profile, so the comparison also crosses profiles.

```
uc-bot lines compared: 24; differences: 0; DLL pass: True
rules=1 rules_digest=249a22a70ff6dd38400301658cc281c2be32df71a8cc8b8c588dd23d08dd27d2 pack_digest=b29c2cf7…
coast 1..3, thrust 1..4, seat-restore 1..5 (restore after tick 2 through uc_checkpoint → fresh session → uc_restore)
race-seat 1, race-pad 1, race-garage 1, dropped-ack 1..3, stale-handoff 1..4 (grant entry points, two clients and an observer)
PASS 8 cases 22 ticks
perturbed: case=thrust tick=2 entity=2 field=vx_mm_s expected=-67 actual=-68
DLL build: ... release flags=-Ctarget-cpu=x86-64 features=none source=fadacbf
```

The same corpus is the `UnrealCitizen.Sim.Corpus` automation test in the editor process: 8 cases, negative control at
tick 2, all sessions released. `scripts/check_determinism.ps1` was rerun on this branch after the second review's fixes.
Every ordered line was equal on `x86_64-pc-windows-msvc` and `x86_64-unknown-linux-gnu` (Arch, WSL2), ending
`PASS 8 cases 22 ticks`, exit 0. So the DLL's witnesses equal Arch's too. The uc-bot contact-pack report has no ABI path
and is not part of the DLL comparison.

## Packaged halves (Phase 0 close, 2026-11-30)

One packaged Development build of `c2_hangar` (`game/scripts/package_showcase.ps1 -Scenario c2_hangar -Config
Development`, owner request). `ucsim.dll`, `ucsim.build.txt` and `ucsim-corpus/` are staged beside the game binaries.

Final runs, on the package rebuilt after the second cross-review's fixes:

```
# Replay: start the package with -Scenario=c2_hangar -SCRpc=8770, then
powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-corpus.ps1 -NoStart -KeepRunning -OutDir out/n1b/corpus-packaged8
uc-bot lines compared: 24; differences: 0; DLL pass: True; perturbed: case=thrust tick=2 ...

# Lifetime: -Exe starts the package; the grant session must be open (WP-N5b); each travel must reach the target map
# under a new world id (/state world.id carries the object's serial number), and the session must publish there (the
# publication serial and tick advance past their values on arrival). The package cooks only Viewer and the scenario
# levels, so the travel goes Viewer -> Viewer (a new world each time). At exit the last session to close, sim or grant,
# must report live_sessions=0 and ucsim_threads=0 (both close lines carry the process counts).
powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-lifetime.ps1 -Exe out/win64/c2_hangar/UnrealCitizen.exe `
  -ExeArgs '-Scenario=c2_hangar' -Cycles 10 -OutDir out/n1b/lifetime-packaged8
scenario c2_hangar: running; ship CRUS_Starlifter_C2 Succeeded, hangar ready True
round 10 epoch=12 tick=298 threads=119 ucsim=4 used=2522 MB peak=5296 MB resyncs=2
quit: exit=0; sessions opened=11 closed=11; last: UCSIM_SESSION closed ... torn=0 resyncs=2 live_sessions=0 threads=115 ucsim_threads=0
PASS lifetime            (lifetime.json: travels 20, grant sessions opened 1 closed 1)

# Travel during a load: after the scenario has loaded, /unload and /load start a fresh C2 load (the scenario's own is
# over before the harness answers), the script travels once the load phase is Exporting, Parsing or Importing, and the
# load must end Cancelled
powershell ... sim-lifetime.ps1 -Exe ... -ExeArgs '-Scenario=c2_hangar' -Cycles 3 -TravelDuringLoad -LoadEntity CRUS_Starlifter_C2 -OutDir out/n1b/lifetime-packaged-midload7
travel during load: from phase Importing to Cancelled, live_sessions=2 ucsim=4
quit: exit=0; sessions opened=4 closed=4; ... live_sessions=0 ... ucsim_threads=0
PASS lifetime
log: ENVIRONMENT cancelled: the world it was loading into was torn down
     VIEWER_LOAD result=ESCLoadPhase::Cancelled entity=CRUS_Starlifter_C2 ... error="the world it was loading into was torn down"
     UCGRANT_SESSION closed actor=1 submitted=3 granted=3 ... live_sessions=1 threads=119 ucsim_threads=2   (the grant session closes first;
                                                                                       the sim session's close is last, at 0)
```

The same mid-load run in the editor game (`-LoadEntity CRUS_Starlifter_C2`, `out/n1b/lifetime-editor-midload7`)
passes the same way. Rounds 1–10 of the packaged run held 119–122 process threads, four ucsim workers and about 2.5 GB
used (5.3 GB high-water, set while the scenario loaded; 0 torn views, 2 resyncs over the start-up and travels). No
`WORLD_TEARDOWN_ROOTED` line in any packaged log. The game's
automation suite (`sim-tests.ps1 -Runs 1`) passes on the final code. The viewer starts with its default hangar shown
(not cancelled at the placeholder world), travels and quits with exit 0; a viewer travel does not bring the hangar back
(nothing asks for it again, as before).

**Correction from the first cross-review.** The first packaged Lifetime pass (`lifetime-packaged3`) could not show that
a travel happened: the script slept and read the session state. With the world id required to change, the next run
failed every travel. The cause was the id, not the travel: it was the world's object index, which the next world of the
same map reuses once the old one is collected. The id now adds the object's serial number. In the package the default
away map, `Viewer_Space`, is not cooked (`ERROR: The map ... does not exist`), so the script now requires the target map
and defaults the away travel to the home map for a package.

**Defects packaging found, fixed in the Phase 0 close:**

1. **Packaged builds did not compile.** `LibraryDir` called `FModuleManager::GetModuleFilename`, which exists only in
   modular builds (`#if !IS_MONOLITHIC`). A monolithic game takes its binaries directory.
2. **Travel crashed the packaged game** (`check(!IsRooted())` in `UWorld::MarkObjectsPendingKill`). The audio
   subsystem's bus submixes are rooted while registered; from the game thread `UnregisterSoundSubmix` only queues the
   unload for the audio thread, so they were still rooted when the world marked its objects. `Deinitialize` now waits
   on an audio command fence after unregistering. SCBridge also logs `WORLD_TEARDOWN_ROOTED <object>` for any rooted
   object left under a world the engine reports destroyed, since the assertion names none.
3. **Travel during a load crashed the game and the viewer.** `USCViewerSubsystem` outlives the world, and a ship load
   (cooked or imported), an environment import or the player kit went on building into the destroyed world (a null
   import job in `StepLoad`; an access violation in the environment job's `BeginBuild`). On the viewer world's cleanup
   each now ends as cancelled. A scenario whose ship was cancelled this way reports `SCENARIO_FAILED`. After the first
   cross-review this covers every load stage (fetching from the archive and parsing as well as building), the player
   kit and extra ship instances, and the bus submixes are created in the transient package, so a world teardown never
   reaches them. After the second: from the viewer world's cleanup until the next world is initialized, world-bound
   requests (a ship, a hangar, the player kit, extra ship instances) are refused, and listeners hear of the
   cancellations only after all of them, so one that answers a cancellation by loading again cannot start in the
   outgoing world. This path has no automated test: it needs a listener that reloads on cancellation.
   **A regression the first fix introduced, found while checking the second:** at start-up a scenario (and the
   viewer's default hangar) asks for its hangar and ship while the engine's placeholder world is the game instance's;
   cleaning that world up at the first map load cancelled them, so the game started without the C2 and the hangar,
   and the scenario dropped. No check looked at the scenario, so the round-1 packaged and editor runs passed without it.
   Now a world that never played cancels only the work bound to it (an import, a streamed level, the kit's import,
   instances); requests, exports and parses carry over to the first real world. "Played" is a world whose actors were
   initialized for play (`OnWorldInitializedActors`), never the placeholder: `HasBegunPlay` cannot tell, since travel
   ends play before the cleanup (final check, Astra). A travel during the Arrow's archive export in the editor game
   ends that load `Cancelled` (`out/n1b/lifetime-editor-midexport`, from phase Exporting). The guard is set on every
   cleanup of the viewer's world and cleared only when the viewer's own next world has its actors (not another PIE
   instance's), and a completed ship's streaming level is dropped with the world. `sim-lifetime.ps1` with `-Scenario`
   first requires the scenario `running` (ship, hangar and prepared cargo in).
   **Audio with `au.RemoveSubmixesFromRoot=0`:** the mixer keeps every submix it loaded rooted, by design, and a device
   created later loads every non-dynamic submix (`InitSoundSubmixes`), so another device may hold the buses: they are
   not unrooted, and in that mode (not the default) each world's buses stay for the process lifetime. They are
   transient, so a teardown never asserts on them. Known limitation of that mode (final check, Astra): a later device,
   such as the next PIE session's, loads the earlier sessions' buses too and processes them silently, so they grow
   with each session. No project config sets the variable; the engine default (1) frees them. Proper ownership (dynamic
   submixes, or one bus set per process) is left for when that mode is needed.
4. **Lifetime script false passes** (final check): an RPC transport error answers `{ok: false}`, whose missing fields
   read as 0 and could satisfy a comparison, so every travel sample must carry its fields; the starting epoch counts as
   used; an exit line with `threads=0` (a failed thread snapshot) fails.

## Shipping half of Lifetime (2026-11-30)

The owner asked for the Shipping package. Shipping has no RPC harness, and a Shipping build kept no log, so the game
target now keeps its log in Shipping (`game/Source/UnrealCitizen.Target.cs`: `bUseLoggingInShipping` with a build
environment of its own, Shipping only; Development keeps the shared one). The viewer's Shipping release already did
(WP-S1).

```
powershell -File game/scripts/package_showcase.ps1 -Scenario c2_hangar -Config Shipping -Out out\win64\c2_hangar-shipping
  BUILD SUCCESSFUL (BuildCookRun 671.82 s); PACKAGED ...\out\win64\c2_hangar-shipping
powershell -ExecutionPolicy Bypass -File game\scripts\sim-lifetime-shipping.ps1 -Exe out\win64\c2_hangar-shipping\UnrealCitizen.exe -Rounds 3 -OutDir out\n1b\lifetime-shipping1
round 1 close=exit=0 sim=1/1 grant=1/1 publications=2208 last: UCSIM_SESSION closed game_instance=GameInstance_2147482530 epoch=2 publications=2208 torn=0 resyncs=2 live_sessions=0 threads=117 ucsim_threads=0
round 2 close=exit=0 sim=1/1 grant=1/1 publications=2226 last: UCSIM_SESSION closed game_instance=GameInstance_2147482530 epoch=2 publications=2226 torn=0 resyncs=1 live_sessions=0 threads=116 ucsim_threads=0
round 3 close=exit=0 sim=1/1 grant=1/1 publications=2226 last: UCSIM_SESSION closed game_instance=GameInstance_2147482530 epoch=2 publications=2226 torn=0 resyncs=1 live_sessions=0 threads=116 ucsim_threads=0
PASS lifetime shipping
```

`sim-lifetime-shipping.ps1` starts the packaged game on its scenario with `-abslog=`. It waits until the log shows all
of the following, and the game has a window:

- the scenario running (`SCENARIO running id=c2_hangar`);
- the sim session open with the library loaded (`UCSIM_SESSION open ... code=ok`) and its first publication;
- the grant session open.

Each launch holds 30 s, then closes the game's window (WM_CLOSE, the way a player quits). The bootstrap must exit with
0 within 120 s. The log must then show:

- one sim session and one grant session, each opened and closed;
- the sim close with `torn=0` and a publication count above zero;
- the last close with `live_sessions=0`, `ucsim_threads=0` and a non-zero thread count;
- no grant failure, fatal error or unhandled exception.

The library is the same build as the Development package (`UCSIM_API code=ok version=2 size=296 capabilities=0x7ff
... source=b778dd5`). In each round the grant session closes first (`live_sessions=1 ucsim_threads=2`), then the sim
session (`live_sessions=0 ucsim_threads=0`). Each sim session reports 1 or 2 resyncs over its run; the Development
package's first session reported 2. Resyncs are recorded but are not a Lifetime check.

Review fixes (Terra, `out/review/n1c-terra.md`). The script now:
- fails a round on `UCSIM_TERMINAL`, and on any error in the sim or grant log categories;
- quotes the `-abslog` path;
- accepts an absolute or default `-OutDir`, a bug `sim-lifetime.ps1` shared;
- refuses `-Rounds` below 1.

Rerun after the fixes, on the same package:

```
sim-lifetime-shipping.ps1 ... -Rounds 0                              -> throws "-Rounds must be at least 1", exit 1
sim-lifetime-shipping.ps1 ... -Rounds 3 -OutDir "out\n1b\lifetime shipping2"   (a path with a space)
round 1 close=exit=0 sim=1/1 grant=1/1 publications=2206 last: UCSIM_SESSION closed ... torn=0 resyncs=1 live_sessions=0 threads=116 ucsim_threads=0
round 2 close=exit=0 sim=1/1 grant=1/1 publications=2170 last: UCSIM_SESSION closed ... torn=0 resyncs=1 live_sessions=0 threads=116 ucsim_threads=0
round 3 close=exit=0 sim=1/1 grant=1/1 publications=2171 last: UCSIM_SESSION closed ... torn=0 resyncs=1 live_sessions=0 threads=116 ucsim_threads=0
PASS lifetime shipping
sim-lifetime-shipping.ps1 ... -Rounds 1 -HoldSec 5                   (default -OutDir) -> PASS, publications=649
```

Negative control (`-Rounds 1 -HoldSec 5 -ExitSec 0`): the window close is given no time, so the game is killed. The
script fails on six checks: the close was killed, sim and grant sessions opened 1 and closed 0, no sim close line
(torn view, publications) and no session closed at exit.

The Shipping compile reported C4701 (a possibly uninitialized `UcGrantView V`) at `UCGrantSubsystem.cpp:421`, in the
release fallback. It is a false positive: `V` is read only when `Rc == UC_OK`, and only `ReadView`, which writes `V`
first, sets that.

## Pending

- Real network sends replace the loopback sender in Phase 2 and are re-measured there (§6).
