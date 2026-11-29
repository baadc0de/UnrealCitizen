# WP-N4 verification — walking aboard a moving ship (spike)

Brief: [`docs/work-packages/WP-N4-walking-aboard-spike.md`](../../docs/work-packages/WP-N4-walking-aboard-spike.md); gate
**Walking** of `docs/04-persistent-universe.md` §6. Run 2026-11-29 on the prepared `c2_hangar` scenario (Crusader C2
Hercules), UnrealCitizen editor target in `-game` mode, SCViewer fork of UE 5.9 (`scviewer/5.9` at `393c8a0688`), D3D12
SM6, Lumen GI and reflections with hardware ray tracing, virtual shadow maps, DLAA, 1920×1080 rendered off screen
(agent mode), RTX 4090, Ryzen 9 9950X3D.

## Verdict

**Pass, with two recorded conditions.** CharacterMovement carries walking aboard the moving ship when the ship is held
fixed in the Unreal world and the universe moves under a root. Every item of the gate is inside its threshold:

| Gate item | Threshold | Measured | |
| --- | --- | --- | --- |
| Additional ship-relative capsule error vs the stationary control, 10-minute corridor loop | ≤ 10 mm p99 | **0.000 mm** p50 / p99 / max, open space and terrain (bit-identical on all 36,001 matched ticks) | pass |
| Lift, ladder, door and seat automation, no edits to their logic | green | **4 / 4 green** at 500 m/s with roll, and in the control; same end positions | pass |
| Stale-epoch applications / duplicate transitions on the frame switch | 0 / 0 | **0 / 0**: 20 crossings, 20 sender switches, 20 transitions in each observer; 18 stale samples arrived and were refused | pass |
| Game-thread cost of the root move | ≤ 1 ms p99 | **0.208 ms** (open space), **0.279 ms** (terrain) | pass |
| Rendered frame time vs the matched control | ≤ +10 % p99 | **+7.7 % / +4.3 %** (open space vs the control before / after), **−1.7 % / +5.7 %** (terrain) | pass |
| Lumen, shadow or terrain discontinuity in captured frames | none visible | none seen; the hold's floor changes between consecutive frames at the controls' noise floor | pass |
| Observer placement vs the sender's frame-local pose | ≤ 50 mm | **9.5 mm p99, 45.6 mm max** (loop); 3.6 mm p99, 19.5 mm max (frame switch) | pass |

Conditions (measured, not tuned away):

1. **Collision under the moving root is expensive.** The gate runs move a collidable station (deck, wall, pillars) and
   a terrain patch drawn without collision: the walker never reaches the terrain. With the same terrain collidable (2,304
   instance bodies teleported each frame) the root move costs **11.05 ms p99** (10.1 ms p50), 11× the budget: about
   4.7 µs per moving body. The approach therefore holds the 1 ms budget only while the collidable content that moves
   relative to the walker's frame stays at a few hundred bodies at most. In the D20 architecture this matches what the
   walker can touch (only content at rest relative to its own frame; contact and landing are Rust's), but it is a rule
   the implementation must keep: collision off for exterior content moving relative to the walker's frame, and content
   co-moving with that frame (a docked station, a landed-on surface) kept out of the per-frame root move. **If the owner
   requires the moving exterior's collision to stay live, this gate item fails and the frame-local Rust capsule motor
   follows (§2.2).**
2. **GPU time grows more than frame time.** In the terrain run the GPU's p99 rose 13–14 % against both controls
   (11.43 ms vs 10.10 / 9.99 ms); the frame time passed because these frames are render-thread bound at 1080p on a
   4090. A GPU-bound configuration (higher resolution, a slower GPU, `-SCMaxQuality`) would likely exceed +10 % with
   the moving terrain. Not measured here.

The capsule error is exactly zero by construction of this configuration, which is the point of it: on the walker's
client the ship, its colliders, the capsule's inputs and the gravity are the same as in the control; only exterior
components move. The 833 mm drift of Orrery spike #1045 came from a moving deck with a written pose and based movement,
which this configuration does not have.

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
  and a terrain patch (48 × 48 instanced 100 m columns, heights a deterministic function of the tile, rows recycled as
  the ship passes and the component rebased every 16 rows to keep instance transforms near its origin). The scenario's
  hangar, the map's meshes and lights and the cargo away from the ship are hidden while a run lasts.
- **Scripted motion.** From docked at the station: 50 m/s² to 500 m/s, then cruise; roll 5°/s about the forward axis
  from 5 s. Open space: the station is left behind. Terrain: the station sits 200 m above the highest terrain column and
  the ship flies along that height, passing the station again 600 m to the side every 60 km (5 passes in 10 min).
  Each moving run covers 297.5 km.
- **Scripted walker.** Ship-relative floor waypoints (the C2 hold, 21 × 8 m), walked and run, a jump each lap, turning
  at ≤ 180°/s; 39 laps in 10 minutes, no waypoint timeouts, no fall recoveries. Fixed 60 Hz steps (`FApp` fixed time
  step for the run) so the moving run and its control see the same inputs at the same ticks; dynamic resolution is held.
- **Pose samples and observers.** Each `TG_PostPhysics` tick records the capsule's frame-local pose; every third tick
  (20 Hz) a sample in ruleset units (frame id, pose epoch, tick, integer millimetres, yaw in 1/65536 turn) goes through
  two simulated channels: A (60–140 ms delay: reorders, never late for its 200 ms display buffer) and B (20–400 ms: late
  and stale samples, 150 ms buffer). Each observer places the walker at its display time by interpolating samples,
  carrying a sample across a frame switch with the frames' known poses, and never applies an epoch older than one it
  applied.
- **Frame switch.** Docked: hold → rear ramp → station deck → back. The walker's frame is the frame of the floor it stands
  on (CharacterMovement's floor component), held 15 ticks before it switches; the epoch increments at each switch.

## Commands

```powershell
# build (UE build lock held; no cargo)
& C:\Users\bojan\UnrealEngine-5.9-src\Engine\Build\BatchFiles\Build.bat UnrealCitizenEditor Win64 Development -Project=C:\Users\bojan\Development\SC_UE_ModelViewer\game\UnrealCitizen.uproject -WaitMutex
# automation (NullRHI)
& C:\Users\bojan\UnrealEngine-5.9-src\Engine\Binaries\Win64\UnrealEditor-Cmd.exe game\UnrealCitizen.uproject -NullRHI -NoSound -unattended -nop4 -nosplash `
  "-ExecCmds=Automation RunTests SCBridge.WalkSpike+SCBridge.Lift+SCBridge.Seat+SCBridge.Doors+SCBridge.FirstPerson+SCBridge.Scenario" "-TestExit=Automation Test Queue Empty"
# the spike (starts c2_hangar with -UCWalkSpike; ~47 min)
powershell -ExecutionPolicy Bypass -File game/scripts/rpc/walk-spike.ps1 -OutDir out/n4/final
```

- Build: `Result: Succeeded`.
- Automation: 28 / 28 Success — `SCBridge.WalkSpike.{FrameTracker, Motion, ObserverEpochs, PoseSample, Terrain}` and the
  unchanged `SCBridge.Lift.*` (7), `SCBridge.Doors.*` (5), `SCBridge.Seat.*` (2), `SCBridge.FirstPerson.*` (3),
  `SCBridge.Scenario.*` (6).
- Normal play: without the switch `/walkspike/start` answers `the walking spike is off (uc.WalkSpike.Enable 1 or
  -UCWalkSpike)` and no fixture exists.
- Results: `out/n4/final/` (gitignored): per run `summary.json`, `ticks.csv` (36,001 rows), `frames.csv`, `shots/`;
  `compare.json`, `traversal.json`, `report.json`, `driver.log`.

## Measurements

### Corridor loop (600 s each, fixed 60 Hz, `walk-spike-compare.ps1`)

Each moving run sits between two matched controls; the second control shows the run-to-run noise of the frame time.
Frame times skip the first second (shader and streaming work at the start of every run).

| Run vs control | Capsule error p50 / p99 / max | Root move p50 / p99 / max | Frame p99 run / control | Δ | GPU p99 run / control |
| --- | --- | --- | --- | --- | --- |
| space vs control | 0 / 0 / 0 mm | 108 / 208 / 1,033 µs | 13.03 / 12.10 ms | +7.7 % | 10.30 / 9.79 ms |
| space vs control (after) | 0 / 0 / 0 mm | | 13.03 / 12.49 ms | +4.3 % | 10.30 / 9.82 ms |
| control (after) vs control | 0 / 0 / 0 mm | 3 / 6 / 115 µs | 12.49 / 12.10 ms | +3.2 % | |
| terrain vs control_terrain | 0 / 0 / 0 mm | 167 / 279 / 1,134 µs | 14.01 / 14.25 ms | −1.7 % | 11.43 / 10.10 ms |
| terrain vs control_terrain (after) | 0 / 0 / 0 mm | | 14.01 / 13.26 ms | +5.7 % | 11.43 / 9.99 ms |
| control_terrain (after) vs control_terrain | 0 / 0 / 0 mm | 3 / 5 / 101 µs | 13.26 / 14.25 ms | −7.0 % | |

The capsule's yaw matched to 0° as well. The terrain fixture's streaming (rows recycled, rebases) costs another
19 µs p99 (296 µs max at a rebase) outside the root move. Game-thread p99: 10.3 ms (space and terrain) vs 8.9–12.1 ms
in the controls.

**Collidable terrain** (`collision_terrain`, 120 s, otherwise the terrain run): root move **10,116 / 11,049 /
13,847 µs** (p50 / p99 / max), frame p99 26.05 ms, game thread p99 25.7 ms. Not a gate run; condition 1 above.

### Frame switch (`switch`, docked, 300 s)

| | Sender | Observer A | Observer B (stress) |
| --- | --- | --- | --- |
| Ramp-foot crossings (from the walker's path) | 20 | | |
| Switches / transitions | 20 | 20 | 20 |
| Duplicates / missed | 0 / 0 | | |
| Stale samples received / applied | | 0 / 0 | **18 / 0** |
| Late samples dropped (of 6,001 sent) | | 0 | 2,293 |
| Placement error p50 / p99 / max | | 0.47 / 3.60 / 19.5 mm | (holds over late gaps; not the placement gate) |

### Observer placement (corridor loop, identical in all six loop runs)

Observer A: 0.43 / 9.54 / 45.6 mm (p50 / p99 / max) over 35,989 display ticks; at display times that fall on a sample
0.71 mm p99 / 0.76 mm max (the integer-millimetre quantization); yaw 0.98° p99, 2.0° max. The p99 and max are 20 Hz
interpolation across the walker's turns and jumps. Observer B (late delivery): 999 mm p99, 1.6 m max: it holds the last
sample over a gap and is the stress channel for the epoch counters only.

### Lift, ladder, door and seat automation (`traversal`)

Run with the existing console commands and RPC routes (`c2-lift.ps1`'s lift sequence, WP-P6's seat and ladder checks),
while the universe moved (terrain run: 0 → 500 m/s, roll reaching 90°, 95 s) and in the matched control:

| Check | Moving | Control | End position (ship-relative cm) |
| --- | --- | --- | --- |
| Door: rear ramp closed, then opened again | green | green | — |
| Lift: hold call button, floor panel Top Deck, ride, walk out | green | green | (−300.00, −355.31, −28.92) in both |
| Ladder: walk-in mount at the foot, climb 7.25 m, top exit | green | green | (192.03, −534.97, −59.34) in both |
| Seat: E at the pilot seat (driver), E again (standing, floor contact, no recovery) | green | green | (3480.21, −26.05, −74.97) in both |

### Captured frames

Matched loop shots (same tick, same walker pose) and visual bursts (the walker at the hold's aft end looking out of the
open ramp; six frames two ticks apart every 10 s, 90 s per mode). Copies in [`wp-n4/`](wp-n4/):

| | |
| --- | --- |
| ![control](wp-n4/loop-t240-control-terrain.jpg) | ![terrain](wp-n4/loop-t240-terrain.jpg) |
| loop, t = 240 s, control (docked) | loop, t = 240 s, terrain run (500 m/s, rolled 95° past three full turns) |
| ![docked](wp-n4/visual-docked-station.jpg) | ![t10](wp-n4/visual-terrain-t10.jpg) |
| docked at the station deck | terrain run, t = 10 s |
| ![t70](wp-n4/visual-terrain-t70.jpg) | ![burst](wp-n4/visual-terrain-t50-burst.jpg) |
| terrain run, t = 70 s | a burst at t = 50 s (six frames, 33 ms apart) |

No popping, flicker, missing terrain rows or shadow jumps between consecutive frames or bursts. The hold's floor (bottom
28 % of the frame) changes between consecutive frames by 0.142 / 0.158 (median / max of 45 pairs, 0–255 grey) in the
terrain run and 0.145 / 0.162 in open space, against 0.138 / 0.148 in the control: the interior's Lumen and shadows hold
still while the sun turns with the roll. The sunlit terrain is overexposed in the hold's exposure (it reads as a pale
field with shaded column faces), which limits what the frames can show about its own lighting.

## Not measured, and why

- **A second client.** The game has no second PIE client or network path (Unreal replication is excluded by D20; the
  session layer is WP-N1 / WP-N5). The second view is the recorded observer above, in process, with simulated channels;
  a real remote client needs `ucsim`'s session and transport.
- **Real-time (variable) steps.** The matched comparison runs at fixed 60 Hz steps; with real frame times
  CharacterMovement differs run to run by itself, so the "additional error" would need a control-vs-control noise floor.
  Not run.
- **Real exterior content under the root.** The station and terrain are synthetic. The scenario's hangar is prepared
  with static mobility (it cannot be attached under a movable root without changing every component's mobility);
  moving real station or planet content (WP-N7) was not measured. The per-body cost above is the estimate.
- **GPU-bound rendering and `-SCMaxQuality`.** Only the default look at 1080p off screen (condition 2).
- **A video.** Visual checks are on still frames and bursts; no recording was reviewed.
- **Lift exit to a moving ground.** The lift's Exit Ship stop (it rests on the first surface below) was not run while
  flying.

## Recommendation

Keep CharacterMovement for walking aboard in the slice, with the ship held fixed and the universe under a moving root,
and carry the two conditions into Phase 1: (1) per-frame root moves carry no live collision for content moving
relative to the walker's frame, and frames co-moving with the walker's (docked, landed) leave the moving root;
(2) re-measure the frame time GPU-bound and with real station / planet content. The avatar's pose already leaves the
client in ruleset units (integer millimetres, quantized yaw, frame id and epoch), so the Rust capsule motor can replace
CharacterMovement later without a format change, as §2.2 requires before witnessing or on-foot combat.
