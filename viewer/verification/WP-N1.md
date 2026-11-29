# WP-N1 verification: ucsim in the UnrealCitizen game (N1b)

Brief: [`docs/work-packages/WP-N1-sim-host-session-abi.md`](../../docs/work-packages/WP-N1-sim-host-session-abi.md), "N1b
Unreal contract". These are the Scheduling, Lifetime and Replay gates of `docs/04-persistent-universe.md` §6. The runs
are from 2026-11-29 on the development machine: Ryzen 9 9950X3D (32 threads) and RTX 4090, Windows 11. The editor is the
SCViewer fork of UE 5.9 (`scviewer/5.9` at `393c8a0688`), running the UnrealCitizen editor target, D3D12 SM6, 1920×1080
rendered off screen (agent mode). `ucsim.dll` is the release build from `game/scripts/build_ucsim.ps1`. Its stamp reads
`rustc 1.100.0 x86_64-pc-windows-msvc release flags=-Ctarget-cpu=x86-64 features=none source=dea6a8f`.

## Verdict

| Gate | Result |
| --- | --- |
| **Scheduling** (rendered `c2_hangar`) | **Pass.** Through thirty 100 ms and thirty 250 ms game-thread-only stalls, every tick ran: 3,632 of 3,632 in each 60.5 s phase. Tick lateness was 0.76 ms p99 and 1.0 ms max. The 20 Hz loopback sender produced 1,211 sends per phase with intervals of 50.6 ms p99 and 50.9 ms max, and dropped none. The game-thread bridge cost 0.027 ms p99 and 0.34 ms max. No receipt was lost or duplicated, no view was torn, and no resync occurred. |
| **Lifetime**, editor half | **Pass.** Three rounds of PIE, map travel and end PIE, two PIE clients in one process, two editor processes, ten session restarts with travel in `-game`, and 40 create/destroy cycles. After each, no session or ucsim thread survived. There was no cross-session state and no torn view. Thread counts and memory high-water marks are recorded below. |
| **Lifetime**, packaged half | **Pending.** It needs packaged Development and Shipping builds, and packaging happens only at the owner's request. |
| **Replay**, DLL half (editor target) | **Pass.** The WP-N2/N5 corpus through `ucsim.dll` in the game matches uc-bot's Windows output in all 24 compared lines. These are the identities line, 22 tick witnesses (three toy logs and five arbitration traces) and the `PASS 8 cases 22 ticks` line. The negative control is detected at tick 2. |
| **Replay**, packaged | **Pending.** It runs with the packaged builds. The corpus is staged beside the binaries and `/sim/corpus` exists in Development packages. |

## What was built

- `game/Source/ThirdParty/UcSimLib`: the external module. It holds the staged `ucsim.h` (checked by
  `build_ucsim.ps1 -CheckHeader`) and `lib/Win64` (gitignored). UBT copies the DLL, `ucsim.build.txt` and
  `ucsim-corpus/*.json` (from `crates/uc-conformance/corpus`) beside the game binaries. The `UnrealCitizen` runtime
  module links it. The viewer never loads it.
- `plugins/SCBridge`: `SCSimTickHooks.h/.cpp`, a hook registry and per-world latch and sample tick functions. The plugin
  has no game dependency.
- `game/Source/UnrealCitizen/{Public,Private}/Sim/`:
  - `FUCSimSession`: handle owner, buffer growth, busy retries, session clock.
  - `UUCSimSubsystem`: one live session per game instance, latch, sample, metrics, input driver, stalls.
  - `AUCSimDebugActor`: display-time interpolation.
  - `UCSimCorpus`: the DLL corpus runner.
  - `UCSimRpc`: the `/sim/*` routes ([WP-H1](../../docs/work-packages/WP-H1-rpc-harness.md)).
  - Automation tests.
- `game/Source/UnrealCitizenEditor/Private/UCSimPIETests.cpp`: the PIE tests, with an order probe character.
- `crates/ucsim/src/session.rs`: the live waits now use the high-resolution timer (see Scheduling).

## Scheduling

`powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-scheduling.ps1 -Seconds 60 -Scenario c2_hangar`
(`out/n1b/scheduling-c2`: `scheduling.json`, `table.txt`, `cpu.txt`, `driver.log`). The prepared Crusader C2 in its
hangar settled after 59.5 s and was rendered with Lumen HWRT, VSM and DLAA, with the debug view on. Each phase ran
60.5 s. The input driver submitted one thrust sample per tick for body 1. Each sample was taken at the frame's
`TG_PrePhysics` latch and submitted at its `TG_PostPhysics` sample. Stalls are `FPlatformProcess::SleepNoStats` on the
core ticker, so they stall only the game thread, while the render thread and the session workers run. The machine
averaged about 25 % CPU (`cpu.txt`).

| Series (ms) | Phase | p50 | p95 | p99 | max |
| --- | --- | ---: | ---: | ---: | ---: |
| Tick lateness (published − tick × 16.667 ms) | no stall | 0.297 | 0.537 | 0.701 | 1.012 |
| | 100 ms stalls | 0.297 | 0.551 | 0.763 | 0.975 |
| | 250 ms stalls | 0.294 | 0.541 | 0.758 | 0.998 |
| Loopback send interval | no stall | 49.997 | 50.408 | 50.590 | 50.795 |
| | 100 ms stalls | 49.999 | 50.422 | 50.584 | 50.825 |
| | 250 ms stalls | 50.009 | 50.395 | 50.521 | 50.892 |
| Game-thread bridge per frame (latch + sample + RPC submits) | no stall | 0.012 | 0.021 | **0.027** | 0.195 |
| | 100 ms stalls | 0.012 | 0.021 | **0.026** | 0.340 |
| | 250 ms stalls | 0.012 | 0.022 | **0.027** | 0.153 |
| Frame time | no stall | 8.868 | 9.774 | 10.621 | 19.824 |
| | 100 ms stalls | 8.882 | 9.812 | 10.812 | 111.303 |
| | 250 ms stalls | 8.882 | 9.890 | 11.033 | 261.080 |
| Input sample → admission | no stall | 1.418 | 1.746 | 2.085 | 2.732 |
| | 100 / 250 ms stalls | 1.411 / 1.433 | 1.736 / 1.758 | 2.021 / 2.068 | 2.911 / 2.550 |
| Input sample → publication (apply tick) | no stall | 14.987 | 18.981 | 19.410 | 20.092 |
| | 100 / 250 ms stalls | 14.947 / 15.003 | 18.987 / 18.955 | 19.415 / 19.421 | 20.048 / 19.963 |
| Input sample → latch (display) | no stall | 17.853 | 26.753 | 27.517 | 29.854 |
| | 100 / 250 ms stalls | 17.891 / 17.903 | 26.880 / 26.827 | 108.755 / 28.633 | 127.467 / 277.435 |
| Input sample → end of that frame | no stall | 26.440 | 35.346 | 36.178 | 39.764 |
| | 100 / 250 ms stalls | 26.525 / 26.531 | 35.521 / 35.528 | 117.209 / 267.965 | 136.560 / 286.508 |
| Measured stall | 100 / 250 ms | 100.568 / 250.394 | | | 101.440 / 251.070 |

Counts in each phase: 3,632 publications and 3,632 new ticks, with 0 resyncs, serial gaps and torn views. There were
1,211 sends and 0 dropped. The phases had 3,632, 3,473 and 3,235 driver samples, all accepted and applied once each.
Driver samples lost: 0. Duplicate terminals: 0. Unknown receipts: 0. Busy reads: 5 frames per phase, each read on the
next frame. Busy submits: 0. The stalls ran 29 and 27 times; the last stalls of each phase fell after its window.

The input-to-publication latency is set by the Rust tick. The input-to-display latency includes the stall: a sample taken
just before a stall is applied on time and shown in the first frame after it. The 100 ms phase's p99 reflects that.
**The bridge cost of 0.027 ms p99 is well inside the 1 ms budget.**

**A timer finding, fixed in this PR.** The first runs had bursts of tick lateness up to 21.6 ms and send intervals of
25-76 ms, lasting a few seconds and unrelated to the stalls (`out/n1b/sched-smoke3`: p99 19.1 ms, `late_ticks` and
`stall_windows`). The scheduler and sender waited with `thread::park_timeout`. That follows the process's system timer
resolution: 15.6 ms on Windows unless a process raises it. UE raises it (`timeBeginPeriod(1)`), but Windows 11 ignores
the request of a process whose window is hidden or minimized, as in agent mode. The new
`crates/ucsim/tests/session.rs::live_deadlines_hold_at_the_default_timer_resolution` failed first: 16.57 ms worst tick
lateness and 12.77 ms send error, with the sawtooth of a 15.6 ms timer. `wait()` now sleeps in slices of at most 4 ms
with `std::thread::sleep`, which on Windows is a high-resolution waitable timer and checks for stop between slices. The
test then measured 0.88 ms and 0.39 ms. A later run without a scenario saturated all 32 hardware threads with the
uncooked editor's own startup work for about 30 s (`out/n1b/sched-smoke5`, `cpu.txt`). It still kept p99 tick lateness
at 1.68, 1.01 and 0.60 ms in its three phases, with single ticks up to 14 ms late; every tick and send happened. Raising
the session threads' priority is noted as an option for Phase 2 if contended play needs it.

## Lifetime (editor half)

`powershell -ExecutionPolicy Bypass -File game/scripts/sim-tests.ps1 -Runs 2` (`out/n1b/tests-final`): this runs
`UnrealCitizen.Sim.*` twice in fresh `UnrealEditor-Cmd -nullrhi` processes, so the second run follows an editor restart.
Both runs had 9/9 tests Success, exit 0, and 6 subsystem sessions opened and 6 closed.

| Test | What it checks | Recorded (run 1 / run 2) |
| --- | --- | --- |
| `Sim.Api` | ABI v2 table (280 bytes), capabilities, major 1 refused, incompatible rules digest refused at creation | |
| `Sim.Session.Live` | the scheduler ticks on its own, the clock estimate is within 5 ms of `uc_status`, ten successive publications (serial +1, tick +1), a thrust admitted and applied at its tick, two workers before destroy and none after | |
| `Sim.Session.Repeated` | 40 live create / stop / stop / destroy cycles: a new epoch each time, no surviving worker | threads 110 → 110 / 111 → 111; ucsim 0 → 0; used 3,172.6 / 3,175.1 MB, high-water unchanged |
| `Sim.Session.ReadBuffers` | first read grows empty buffers, claims make granted / denied receipts, `UC_NO_DATA` when caught up, a foreign cursor and an expired cursor resynchronise to the latest baseline | |
| `Sim.Corpus` | the corpus through the DLL (below), sessions released | |
| `Sim.Interpolation` | bracketing, before the oldest, hold after the newest | |
| `Sim.PIE.TickOrder` | the PIE world has the hook subsystem. A spawned character is bound as it spawns: its tick and its movement depend on the latch; the sample depends on its tick, movement and post-physics movement. Over 30 frames: latch < character tick < sample in each | movers bound 2 |
| `Sim.PIE.Lifetime` | 3 × (start PIE → session ticking → `OpenLevel` to `Viewer_Space` → same epoch, hooks in the new world, no torn view → end PIE → 0 sessions, 0 ucsim threads) | ucsim threads 0 → 2 → 0 each round; process threads 80 → 84 → 82 (82 → 84 → 83 run 2); epochs 1, 2, 3 in each process; 0 resyncs across travel; peak 2,950 → 3,977 MB |
| `Sim.PIE.TwoClients` | two standalone PIE clients in one process: separate game instances, handles and epochs (5, 6), four workers. A +500 mm/s thrust on client A gives A's body 1 560 mm/s; B's stays 60 mm/s and B never sees A's request. End PIE leaves 0 sessions and 0 ucsim threads | threads 87 → 112 after end (the second PIE window's engine threads); peak 12.4 / 11.9 GB (the second viewer instance) |

`powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-lifetime.ps1 -Cycles 10` (`out/n1b/lifetime-game`) runs
in `-game`, the editor target. Ten rounds of `/sim/restart` were run, each followed by travel to `Viewer_Space` and back.
Every round had one live session with two workers and a new epoch (2-11), kept across both travels. There were no torn
views and no terminal error. Three resyncs occurred in round 8: a travel hitch outran the 32-publication history, and the
reader recovered with the latest baseline as designed. Process threads stayed at 133-134; ucsim threads were 2 during
play and 0 after quit. `/quit` exited 0, with 11 sessions opened and 11 closed. Used memory rose from 5.3 to 12.8 GB over
the travels and settled at 9.6-10.0 GB. That is the uncooked maps' content: 40 session cycles alone do not move it
(`Sim.Session.Repeated`).

**Found and fixed in this PR (shared plugin).** The first two-client run crashed at end PIE in
`USCViewerSubsystem::Deinitialize`. `FSCViewerAutomation` registered its `sc.*` console commands for every game instance.
The second instance received the first one's objects and unregistered them after they had been deleted (an access
violation in `FConsoleManager::UnregisterConsoleObject`). The commands are now registered once per process
(`SCViewerAutomation.cpp`).

## Replay (DLL half)

`powershell -ExecutionPolicy Bypass -File game/scripts/rpc/sim-corpus.ps1` (`out/n1b/corpus-final/corpus.json`) builds
uc-bot as `check_determinism.ps1` does (locked, no default features, `x86_64-pc-windows-msvc`, `-Ctarget-cpu=x86-64`,
dev profile). It then starts the game and compares `/sim/corpus` with uc-bot's stdout line for line. The DLL is the
release profile, so the comparison also crosses profiles.

```
uc-bot lines compared: 24; differences: 0; DLL pass: True
rules=1 rules_digest=249a22a70ff6dd38400301658cc281c2be32df71a8cc8b8c588dd23d08dd27d2 pack_digest=b29c2cf7…
coast 1..3, thrust 1..4, seat-restore 1..5 (restore after tick 2 through uc_checkpoint → fresh session → uc_restore)
race-seat 1, race-pad 1, race-garage 1, dropped-ack 1..3, stale-handoff 1..4 (grant entry points, two clients and an observer)
PASS 8 cases 22 ticks
perturbed: case=thrust tick=2 entity=2 field=vx_mm_s expected=-67 actual=-68
```

The same corpus is the `UnrealCitizen.Sim.Corpus` automation test in the editor process: 8 cases, negative control at
tick 2, all sessions released. Windows and Arch agree per WP-N2. `scripts/check_determinism.ps1` was rerun on this
branch after the `session.rs` change. Every ordered line was equal on `x86_64-pc-windows-msvc` and
`x86_64-unknown-linux-gnu` (Arch, WSL2), ending `PASS 8 cases 22 ticks`, exit 0. So the DLL's witnesses equal Arch's too.
The uc-bot contact-pack report has no ABI path and is not part of the DLL comparison.

## Pending

- **Packaged Lifetime and Replay:** packaged Development and Shipping builds (`game/scripts/package_showcase.ps1`)
  are made only on the owner's request. `ucsim.dll`, `ucsim.build.txt` and `ucsim-corpus/` are runtime dependencies of
  the game, so they are staged. `/sim/corpus` and `sim-lifetime.ps1` run against a Development package. Shipping has no
  RPC; there the check is that the DLL loads and a clean exit closes the sessions (log `UCSIM_SESSION`).
- Real network sends replace the loopback sender in Phase 2 and are re-measured there (§6).
