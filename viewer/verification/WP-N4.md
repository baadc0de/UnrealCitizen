# WP-N4 verification — walking aboard a moving ship (spike)

Brief: [`docs/work-packages/WP-N4-walking-aboard-spike.md`](../../docs/work-packages/WP-N4-walking-aboard-spike.md); gate
**Walking** of `docs/04-persistent-universe.md` §6. Run 2026-11-29 on the prepared `c2_hangar` scenario (Crusader C2
Hercules), UnrealCitizen editor target in `-game` mode, SCViewer fork of UE 5.9 (`scviewer/5.9` at `393c8a0688`), D3D12
SM6, Lumen GI and reflections with hardware ray tracing, virtual shadow maps, DLAA, 1920×1080 rendered off screen
(agent mode), RTX 4090, Ryzen 9 9950X3D. This record replaces the first one after Codex Astra's cross-review of PR #81
(`out/review/n4-astra.md`); every number below is from the second full run (`out/n4/final2`, 18:15–19:11).

## Verdict

**The §6 Walking criteria pass; the full WP-N4 brief fails.** Under the brief's all-items rule the failure selects the
frame-local Rust capsule motor as a Phase 1 work package (§2.2); §6 says neither outcome blocks Phase 1.

- **§6 criteria — pass.** No additional ship-relative capsule error against the stationary control over the 10-minute
  corridor loop (identical at the logged precision, 0.000001 cm, on all 36,001 matched ticks, open space and terrain);
  zero stale-epoch applications and zero duplicate or missed transitions on the scripted frame switch.
- **Brief, rendered frame time — fails for outward views over terrain.** Looking out of the open ramp while flying over
  the terrain, the frame time's p99 is **+20.1 % to +22.1 %** against stationary controls frozen at the same flight's
  poses (GPU p99 +30 %); the slow frames are render-thread bound. Over open space the same comparison gives +7.7 %, and
  in the corridor (walking the hold) +2.9 % to +6.0 %. The cost comes from moving the exterior content every frame, not
  from walking.
- **Brief, observer placement — failed with the first observer, passes with velocity-carrying samples.** The linear
  20 Hz observer misplaced the walker by **53.02 mm** at the C2 ladder's exit clip (51.84 mm two ticks before), and the
  stationary control reproduces both values exactly: it is remote-display interpolation across a step in speed, not a
  cost of the moving universe. With samples that carry velocity (integer mm/s) and cubic Hermite interpolation the
  maximum over all continuous traversal is **32.77 mm** (31.35 mm in the loop, 23.45 / 32.77 mm in the moving / control
  traversal, 26.45 mm on the frame switch). The linear result stays recorded as the brief's first measurement.

| Item | Threshold | Measured | |
| --- | --- | --- | --- |
| Additional ship-relative capsule error, corridor loop (§6) | ≤ 10 mm p99 | **0** at logged precision (p50 / p99 / max), space and terrain; yaw identical | pass |
| Injected errors seen by that comparison | detected | 1 mm transform error from tick 1800: 1.000 mm from tick 1800; one-tick steering delay from 1800: diverges from tick 1810 (5.0 m max) | pass |
| Lift, ladder, door, seat automation | green, no logic edits | **4 / 4 green** at 500 m/s with roll and in the control; same end positions | pass |
| Frame switch (§6): stale applications / duplicates / missed | 0 / 0 / 0 | **0 / 0 / 0**: 20 crossings each matched to one switch; 18 stale samples arrived (stress channel), none applied | pass |
| Root move, game thread | ≤ 1 ms p99 | **0.156 ms** (space), **0.229 ms** (terrain), render-only terrain | pass |
| Rendered frame time, corridor | ≤ +10 % p99 | +2.9 % / +3.1 % (space), +6.0 % / +5.6 % (terrain), before / after controls | pass |
| Rendered frame time, outward views vs frozen in-flight controls | ≤ +10 % p99 | **+20.1 % … +22.1 %** (terrain), +7.7 % … +7.8 % (space) | **fail** |
| Lumen / shadow / terrain discontinuity | none visible | none in the sampled frames, nor across a terrain rebase and a frame switch (consecutive frames) | pass (sampled) |
| Observer vs sender's frame-local pose | ≤ 50 mm | linear: **53.02 mm** (ladder exit); Hermite: **32.77 mm** max | fail → pass |

**Exterior collision (a condition, measured).** The gate runs move a collidable station (six bodies) and a terrain
drawn without collision (the walker never reaches it). With the terrain collidable, the root move costs
**0.90 ms p99 at 144 bodies, 2.81 ms at 576, 5.98 ms at 1,296 and 10.97 ms at 2,304** (p50: 0.62 / 2.27 / 4.98 /
9.63 ms): close to linear for this fixture, about 4.7 µs per body at p99 (4.2 µs at p50) above the render-only root
move, and already at the 1 ms budget near 150 bodies. Exterior content that moves relative to the walker's frame cannot
keep live collision under the moving root.

## The fixture (TEST FIXTURE, game module)

`game/Source/UnrealCitizen/Private/WalkSpike/`: `AUCWalkSpikeFixture` (`UCWalkSpike.h/.cpp`), its plain logic
(`UCWalkSpikeModel.h`, tested by `SCBridge.WalkSpike.*`), console commands and RPC routes (`UCWalkSpikeCommands.cpp`).
Nothing in it is game content or a game value; nothing runs unless `uc.WalkSpike.Enable` is 1 (`-UCWalkSpike`). The
shared plugin is unchanged.

- **Ship held fixed.** The C2 stays at its Unreal transform; a movable universe root is placed each frame at
  `ShipInUniverse(t)⁻¹ · ShipWorld` in `TG_PrePhysics`, ahead of the walker (the walker's tick depends on the fixture).
  The ship's drift was 0 cm in every run.
- **Synthetic exterior** (`*_TestFixture` components, all movable, SceneComponent.cpp:2380): a station (a collidable
  deck under the ship's footprint and 100 m behind the tail at the scenario floor's height, a wall, four pillars, a
  beam, two shadowed point lights), the sun (directional, 2,500 lux, fixed in the universe, so it turns with the roll),
  and a terrain patch (48 × 48 instanced 100 m columns by default, heights a deterministic function of the tile, rows
  recycled as the ship passes and the component rebased every 16 rows). The scenario's hangar, the map's meshes and
  lights and the cargo away from the ship are hidden while a run lasts; each actor's collision switch and each light's
  visibility are restored as they were found, also when a start fails.
- **Scripted motion.** From docked at the station: 50 m/s² to 500 m/s, then cruise; roll 5°/s about the forward axis
  from 5 s. Open space: the station is left behind. Terrain: the ship flies 200 m above the highest terrain column,
  passing the station again 600 m to the side every 60 km. `t0` starts the motion clock later (cruise); `freeze_step`
  holds the universe still and jumps it to the motion's pose every so many seconds (the frozen controls).
- **Scripted walker.** Ship-relative floor waypoints (the C2 hold, 21 × 8 m), walked and run, a jump each lap, turning
  at ≤ 180°/s; 39 laps in 10 minutes, no waypoint timeouts, no fall recoveries. Fixed 60 Hz steps (`FApp` fixed time
  step for the run); dynamic resolution held.
- **Pose samples and observers.** Each `TG_PostPhysics` tick records the capsule's frame-local pose; every third tick
  (20 Hz) a sample in ruleset units (frame id, pose epoch, tick, integer millimetres, velocity in integer mm/s, yaw in
  1/65536 turn, discontinuity generation) goes through two simulated channels: A (60–140 ms: reorders, never late for
  its 200 ms display buffer) feeds the linear observer **A** and the Hermite observer **H**; B (20–400 ms: late and
  stale samples, 150 ms buffer) feeds observer **B**, the epoch-counter stress case. A pose jump over 1 m in one tick
  (a scripted setup teleport) starts a new generation; no observer interpolates across one, and display ticks within
  three ticks of a teleport are reported apart from continuous traversal. The truth an observer is compared with is
  the sender's pose at the display time, found by the ticks' own times and interpolated between them.
- **Frame switch.** Docked: hold → rear ramp → station deck → back. The walker's frame is the frame of the floor it
  stands on, held 15 ticks before it switches; the epoch increments at each switch.

## Commands

```powershell
& C:\Users\bojan\UnrealEngine-5.9-src\Engine\Build\BatchFiles\Build.bat UnrealCitizenEditor Win64 Development -Project=C:\Users\bojan\Development\SC_UE_ModelViewer\game\UnrealCitizen.uproject -WaitMutex
& C:\Users\bojan\UnrealEngine-5.9-src\Engine\Binaries\Win64\UnrealEditor-Cmd.exe game\UnrealCitizen.uproject -NullRHI -NoSound -unattended -nop4 -nosplash `
  "-ExecCmds=Automation RunTests SCBridge.WalkSpike+SCBridge.Lift+SCBridge.Seat+SCBridge.Doors+SCBridge.FirstPerson+SCBridge.Scenario" "-TestExit=Automation Test Queue Empty"
powershell -ExecutionPolicy Bypass -File game/scripts/rpc/walk-spike.ps1 -OutDir out/n4/final2    # ~56 min; exit 1 on a failed check
```

- Build: `Result: Succeeded`.
- Automation: 29 / 29 Success — `SCBridge.WalkSpike.{FrameTracker, Motion, ObserverEpochs, ObserverSpeedStep, PoseSample,
  Terrain}` and the unchanged `SCBridge.Lift.*` (7), `SCBridge.Doors.*` (5), `SCBridge.Seat.*` (2),
  `SCBridge.FirstPerson.*` (3), `SCBridge.Scenario.*` (6). `ObserverSpeedStep` reproduces the ladder exit: linear
  interpolation cuts the corner by more than 40 mm, Hermite stays under 25 mm, and no interpolation crosses a teleport.
- The driver (relative `-OutDir`, resolved before it goes to the game) exits 1 with four failures, all the outward
  terrain timing pairs (`report.json`, `compare.json`). The comparison refuses missing runs, runs that did not end as
  expected, and runs whose lengths or tick ids differ.
- Normal play: without the switch `/walkspike/start` answers `the walking spike is off (uc.WalkSpike.Enable 1 or
  -UCWalkSpike)` and no fixture exists. `terrain_collision` accepts 1 / 0 / true / false and refuses anything else.

## Measurements

### Corridor loop (600 s each, fixed 60 Hz, matched ticks)

Each moving run sits between two matched controls (A B A). Frame times from tick 60.

| Run vs control | Capsule error | Root move p50 / p99 / max | Frame p99 run / control | Δ | GPU p99 run / control |
| --- | --- | --- | --- | --- | --- |
| space vs control | 0 / 0 / 0 | 103 / 156 / 318 µs | 12.34 / 11.99 ms | +2.9 % | 10.27 / 9.80 ms |
| space vs control (after) | 0 / 0 / 0 | | 12.34 / 11.97 ms | +3.1 % | 10.27 / 9.80 ms |
| control (after) vs control | 0 / 0 / 0 | 3 / 6 / 123 µs | 11.97 / 11.99 ms | −0.2 % | |
| terrain vs control_terrain | 0 / 0 / 0 | 153 / 229 / 637 µs | 12.93 / 12.20 ms | +6.0 % | 11.45 / 10.02 ms (+14.3 %) |
| terrain vs control_terrain (after) | 0 / 0 / 0 | | 12.93 / 12.24 ms | +5.6 % | 11.45 / 10.00 ms (+14.5 %) |
| control_terrain (after) vs control_terrain | 0 / 0 / 0 | | 12.24 / 12.20 ms | +0.3 % | |

"0" is identity at the logged precision (positions to 0.000001 cm, yaw to 0.0001°); the runs are deterministic at
fixed steps and nothing the walker touches moves, so zero is the expected result of this configuration. That the
comparison sees an error when there is one: **`inject_transform`** (the logged pose expressed in a held frame 1 mm off,
from tick 1800) differs by exactly 1.000 mm from tick 1800 on; **`inject_order`** (the walker's steering applied one
tick late from tick 1800) diverges from tick 1810 and reaches 5.0 m.

### Outward views: moving vs a stationary control frozen at in-flight poses (no screenshots)

The walker stands at the hold's aft end looking out of the open ramp. Each moving minute (motion from t = 60 s: cruise,
rolling through one full turn) sits between frozen controls that show the same flight's eight poses, 45° of roll
apart, 9 s each; the 60 ticks after each jump to a new pose are left out (caches rebuilding).

| | Moving wall p99 | Frozen wall p99 (before / after) | Δ | GPU p99 moving / frozen | Slow frames limited by |
| --- | --- | --- | --- | --- | --- |
| terrain, minute 1 | 11.24 ms | 9.35 / 9.29 ms | **+20.1 % / +20.9 %** | 10.27 / 7.85–7.89 ms (+30 %) | render thread 42 of 43 |
| terrain, minute 2 | 11.34 ms | 9.29 / 9.37 ms | **+22.1 % / +21.1 %** | 10.27 / 7.89–7.90 ms (+30 %) | render thread 42 of 43 |
| space, minute 1 | 9.77 ms | 9.06 / 9.07 ms | +7.8 % / +7.7 % | 8.40 / 7.65–7.67 ms | render thread 42 of 43 |
| space, minute 2 | 9.77 ms | 9.07 / 9.07 ms | +7.8 % / +7.7 % | 8.43 / 7.67 ms | render thread 42 of 43 |

The three frozen controls of each mode agree to 0.1 ms (terrain 9.35 / 9.29 / 9.37 ms, space 9.06 / 9.07 / 9.07 ms).
Moving, the render thread's p99 rises from 9.2 to 11.2 ms over terrain (game thread 6.5 → 6.8 ms); the GPU rises too,
but the slowest frames wait on the render thread (frame time ≈ the longest of game thread, render thread and GPU). The
2,304 moving terrain instances and the moving shadowed lights are what the render thread updates every frame. The
screenshot runs of the first record (`visual_*`, outward, bursts of screenshots, the control looking at the dock) give
+14.8 % wall / +28.8 % GPU p99 over terrain and +3.0 % / +6.2 % in space against the docked control: reported apart,
not a gate.

### Exterior collision (`collision_n*`, 60 s each, terrain run with collidable columns)

| Collidable terrain bodies | 144 | 576 | 1,296 | 2,304 |
| --- | --- | --- | --- | --- |
| Root move p50 / p99 | 0.62 / 0.90 ms | 2.27 / 2.81 ms | 4.98 / 5.98 ms | 9.63 / 10.97 ms |
| Frame p99 | 12.57 ms | 12.69 ms | 17.32 ms | 24.76 ms |

The station's six collidable parts move in every run. Four points on this fixture; real content (other shapes, compound
bodies, a static-mobility hangar converted to movable) was not measured.

### Frame switch (`switch`, docked, 300 s)

20 crossings of the ramp's foot (from the walker's path alone), 20 epoch changes, each crossing matched to one switch
(the first at tick 646 → epoch change at tick 660), 0 missed, 0 duplicates. Observers A / H / B: 20 transitions each,
0 stale applications; B received 18 stale and 2,293 late samples. Placement error A 0.48 / 3.60 / 19.49 mm,
H 0.48 / 2.77 / 26.45 mm (p50 / p99 / max).

### Observer placement

| Runs | A (linear) p99 / max | H (Hermite) p99 / max | At sample instants (quantization) |
| --- | --- | --- | --- |
| Corridor loop (each of the six) | 9.54 / 45.60 mm | 3.93 / 31.35 mm | 0.76 mm max |
| Frame switch | 3.60 / 19.49 mm | 2.77 / 26.45 mm | 0.86 mm max |
| Traversal, moving | 3.78 / **53.02** mm | 1.45 / 23.45 mm | 0.77 mm max |
| Traversal, control | 3.63 / **53.02** mm | 1.31 / 32.77 mm | 0.78 mm max |

The two traversal maxima of observer A are the ladder exit (51.84 and 53.02 mm at ticks 3893 and 3913 of the moving run,
the same values at 3908 and 3928 in the control; the RPC-driven checks start at slightly different ticks): the ladder's
exit clip steps from 0.43 to 4.8 m/s between two samples and back to rest, and linear interpolation cuts both corners.
Observer H's maximum there is 23.45 mm; its overall maximum, 32.77 mm, is the seat's stand-up clip in the control. Each traversal also has three scripted setup teleports (the checks place the
walker with `sc.FP.Teleport`): 21 display ticks next to them, up to 38.7 m off, kept apart from continuous traversal.
Observer B (late delivery) holds over gaps (999 mm p99); it exists for the epoch counters. Observer A's and H's results
hold for their delivery condition (60–140 ms, 200 ms buffer).

### Lift, ladder, door and seat automation (`traversal`)

The existing console commands and RPC routes (`c2-lift.ps1`'s lift sequence, WP-P6's seat and ladder checks), while the
universe moved (terrain run: 0 → 500 m/s, roll reaching 90°, 95 s) and in the control:

| Check | Moving | Control | End position (ship-relative cm) |
| --- | --- | --- | --- |
| Door: rear ramp closed, then opened again | green | green | — |
| Lift: hold call button, floor panel Top Deck, ride, walk out | green | green | (−300.00, −355.31, −28.92) in both |
| Ladder: walk-in mount at the foot, climb 7.25 m, top exit | green | green | (192.03, −534.97, −59.34) in both |
| Seat: E at the pilot seat (driver), E again (standing, floor contact, no new recovery) | green | green | (3480.21, −26.05, −74.97) in both |

### Captured frames

What was sampled: matched loop shots (same tick, same pose, every 60 s), visual bursts (six frames two ticks apart every
10 s, 90 s per mode, outward), **41 consecutive outward frames across the terrain rebase at tick 487** of a terrain run
(`continuity_terrain`, ticks 466–506) and **51 consecutive frames across the first arrival on the station deck and its
frame switch** (`switch`, ticks 630–680). Copies in [`wp-n4/`](wp-n4/):

| | |
| --- | --- |
| ![control](wp-n4/loop-t240-control-terrain.jpg) | ![terrain](wp-n4/loop-t240-terrain.jpg) |
| loop, t = 240 s, control (docked) | loop, t = 240 s, terrain run (500 m/s, rolled 95° past three turns) |
| ![rebase](wp-n4/continuity-rebase-ticks485-488.jpg) | ![switch](wp-n4/continuity-switch-ticks645-661.jpg) |
| ticks 485–488 across the rebase at 487 | ticks 645, 646 (onto the deck), 659, 661 (switch at 660) |
| ![t20](wp-n4/visual-t20-control-terrain-space.jpg) | ![t70](wp-n4/visual-terrain-t70.jpg) |
| t = 20 s: control, terrain, space | terrain run, t = 70 s |

In those frames: no popping, smearing, shadow jumps, missing terrain rows or abrupt Lumen changes. Across the rebase the
outward region's change between consecutive frames (0–255 grey, the terrain moving 6–7 m per frame) is 3.27 → 3.96 →
3.48 at ticks 486 → 487 → 488, inside the window's own range (2.29 to 4.99, median 3.48). Across the switch the frames
barely change (0.17 at the switch's tick 660; the largest step, 0.78 at 645, is the camera stepping off the ramp onto
the deck). The hold's floor changes between consecutive burst frames by 0.142 / 0.154 (median / max) over terrain and
0.146 / 0.158 in space, against 0.138 / 0.146 in the control.

The control and the moving runs differ in lighting throughout each burst, consistently with what is outside: at 20 s
(`visual_*-003`) the docked control sees the lit station deck beyond the ramp and its overhead panels are brighter and
more neutral (light bounced off the deck); space shows a black opening; terrain a pale, dark-lined surface on the
right. At 50 s (`visual_terrain-006` vs `visual_control_terrain-006`) the terrain crosses the left side diagonally while
the dock and its shadow stay fixed in the control. The sunlit terrain is overexposed in the hold's exposure, and the
floor metric says little about exterior lighting: the claim covers the sampled frames only.

## Not measured, and why

- **A second client.** No second PIE client or network path exists (Unreal replication is excluded by D20; the session
  layer is WP-N1 / WP-N5). The second view is the in-process recorded observer with simulated channels.
- **Real-time (variable) steps.** The matched comparison runs at fixed 60 Hz steps; the observers' truth lookup now
  works for variable steps, but no variable-step pair (it needs a control-vs-control noise floor) was run.
- **An independent reference for the passenger's universe pose** (replaying one input sequence and reconstructing the
  pose through acceleration, roll and a handoff outside the engine). The injected errors check the comparison; they do
  not replace such a reference.
- **Real exterior content under the root** (the prepared hangar is static mobility; WP-N7's planet). The collision
  series is on the synthetic terrain only.
- **GPU-bound rendering and `-SCMaxQuality`.** Only the default look at 1080p off screen.
- **A video.** Visual checks are on still frames, bursts and the two consecutive-frame windows.
- **Lift exit to a moving ground.** The lift's Exit Ship stop was not run while flying.

## Recommendation

Per the brief, record the failure and take the frame-local Rust capsule motor as a Phase 1 work package (§2.2). What the
spike showed for that decision: CharacterMovement itself walks a held-still ship without error, through its lifts,
ladders, doors and seats, and the frame switch is clean; what fails is the price of moving the whole exterior every
frame (render-thread time in outward views over terrain, and collision that cannot move with it). Remote display needs
velocity in the avatar's samples (or a higher rate) to keep traversal clips inside 50 mm. The pose already leaves the
client in ruleset units (integer millimetres and mm/s, quantized yaw, frame id, epoch), so the motor can replace
CharacterMovement without a format change.
