# WP-F6 — The quantum leg

Phase 1, wave 3 (`docs/work-packages/WP-F0-phase1-plan.md`, row F6). F1 gave the registry, the tick dispatch and the
command ABI; F2 the flight section, which carries the fitted quantum drive; F3 the world section with its quantum
destinations; F4 the seam, the motion lattice and pilot authority; F5 the spinning body frames and the stage-6 grid
crossings. F6 lands, in `crates/uc-rules/src/quantum.rs`:
- the **quantum drive's state machine**: spool, target, calibration, engage, transit, arrival, cooldown and abort,
  driven by pilot orders under the `FlightControl` fence;
- **the leg**: the client's acceleration law (two acceleration stages, cruise, mirrored braking) on F4's motion
  lattice, as **progress along a route identity**, never through cells;
- **departure and arrival** as frame changes: the arrival crossing into the destination's frame (Hurston's rotating
  frame on the route) committed and evented exactly once;
- the **quantum section** (kind 6), which carries every field of the fitted drive that the client's drive reads.

**Acceptance (F0, row F6).** "Green Glade → Hurston arrival reproducible to the tick; the arrival crossing evented
once; no per-cell work in transit." The Phase 1 trip is station (Green Glade, at L1) → quantum → land at Lorville →
walk out. F6's leg ends at Hurston's arrival point; how the trip reaches Lorville from there is owner question 1 (§16).

**Sources.**
- F2's flight section (`uc-pack/src/flight.rs` `Quantum`, `QuantumProfile`), F3's world section and its amendments
  (`WP-F3-world-pack.md` §2 "Quantum destinations", §5.4, "Amendments"), F5's frames and crossings
  (`WP-F5-gravity-atmosphere.md` §2), `docs/pu/data-inventory.md` §2 (N3's drive and destination tables); the code at
  `b3f1d64`. Build: LIVE `4.10.201.48085`.
- The prepared route bundle (`out/f3/phase1-bundle.pack`, `scviewer pack-json --part world`) and the Golem's drive
  record (`scviewer record fc3fadaa-cd29-4ac5-a2f5-51d4988d3def`), read for this brief.
- **The client's drive** (§2), established from the client and cited as `StarCitizen.exe 4.10.201.48085 sub_<addr>`.
  The brief describes its behaviour in its own words; the implementation is our own. Every value comes from data
  (DataCore, the world section); no client constant enters the rules.

**Provenance in this brief.** As in F5: an item is **Sourced** when its values come from data and its law is the
client's, cited; **Declared** when F6 had to choose, with the reason and a register row (§13). §14 lists every
declared item with its trigger and consequence.

## Deliverables, in order

1. **PR 1 — the quantum section.** Kind 6 (`quantum`) schema 1 for every ship (§3): both drive profiles, every scalar
   leaf of `SCItemQuantumDriveParams`, the tank; the writer in `sim-pack`, the archive test checked against the record
   schema both ways; the ruleset's ship requirement `(quantum, 1)`; the rules' admission of every field F6 reads (§9);
   every committed fixture and the prepared scenarios' packs re-written. No behaviour changes. Acceptance: §12 PR 1.
2. **PR 2 — the leg.** The state machine and orders (§4), spool, calibration and cooldown (§5), the plan and the motion
   law (§6), departure and arrival (§7), `UC_QUANTUM` and the `UcQuantum` publication (ABI v3.3), registry encoding 4
   and checkpoint v6 (§8), the corpus, the real-route witness and the cost. Acceptance: F0's exit check (§12 PR 2).
3. **PR 3 — the surface leg** (only if the owner chooses option (a) of question 1): the client's spline jump from a
   body's arrival point to a destination on its surface (Lorville). Its scope is fixed in §18; its design is written
   after PR 2 merges and reviewed before it starts, as F4's PR 2 was.

## 1. What exists (from the code)

- **The slot.** `crates/uc-rules/src/quantum.rs` holds only its module header (F1's skeleton). `Ruleset::CoreEvent` is
  `Never`: no rule emits an event, and `UcEvent`s are the stage-1 commands' outcomes only (`ucsim/src/host.rs:322`).
- **The drive in the pack.** F2's `flight` section (kind 3) carries `Quantum { drive, tank, params, spline,
  disconnect_range_mm, tank_capacity_uscu }`, each `QuantumProfile { drive_speed_mm_s, engage_speed_mm_s,
  stage_one_accel_mm_s2, stage_two_accel_mm_s2, spool_up_us, cooldown_us, calibration_delay_us }`. It does **not**
  carry the calibration rate, the calibration requirements, the two calibration angle limits or the jump range, which
  the client's drive reads (§2.4, Appendix A). Nothing in the rules reads `Flight::quantum`.
- **The Golem's drive** (`QDRV_JUST_S01_Goliath`, `SCItemQuantumDriveParams`, LIVE 4.10.201.48085):

  | Field (`params`) | Value | Field (`params`) | Value |
  |---|---|---|---|
  | `driveSpeed` | 219,200,000 m/s | `calibrationRate` | 1,000 per s |
  | `engageSpeed` | 1,500 m/s | `minCalibrationRequirement` | 5,000 |
  | `stageOneAccelRate` | 10,246,910 m/s² | `maxCalibrationRequirement` | 10,000 |
  | `stageTwoAccelRate` | 24,495,000 m/s² | `calibrationProcessAngleLimit` | 5° |
  | `spoolUpTime` | 5.3 s | `calibrationWarningAngleLimit` | 8° |
  | `cooldownTime` | 14.4 s | `calibrationDelayInSeconds` | 1.5 s |
  | `jumpRange` (drive) | 3.4028230607370965 × 10³⁸ | `disconnectRange` (drive) | 20,646 m |

  `splineJumpParams` holds the same fields (500,000 m/s, 250 and 50,000 m/s², spool 4 s, cooldown 10 s; N3 §2).
- **The destinations** (F3's world section, `out/f3/phase1-bundle.pack`; frame indices of the world section; radii
  in the pack's µm):

  | Destination | Frame | Marker | Adoption | Arrival | Obstruction | Detection offset |
  |---|---|---|---|---|---|---|
  | `StarMapObject.Stanton1` (Hurston) | 2, Hurston (body) | origin, **Sourced** | 128,354,896 m | 1,050 km | 1,008.9 km | 10 km |
  | `StarMapObject.Stanton1_Lorville` | 3, Lorville city | origin, **Declared** (city pivot, F3 §5.4) | 0 | 20 km | 0 | 10 km |
  | `StarMapObject.RR_HUR_L1` (Green Glade) | 6, Green Glade station | origin, **Sourced** | 25 km | 24 km | 8 km | 10 km |

- **The geometry.** Hurston's frame lies at (0, 12,850,457,093 m, 0) in the star frame (pack basis) with identity
  `q_epoch`, spinning about its +Z once per 8,928,000 ms (F5). Green Glade's pivot is 1,289,044.655 km from Hurston's
  centre (N3 §3). Lorville's city frame sits 1,000.85 km from Hurston's centre at about 34.9° latitude.
- **Stage 6** (`World::advance`, `world.rs:402`): F5's grid crossings run for every entity whose sample was not
  `OutOfRange`. F5 §2.5: "F6's arrival commits its own frame change and does not rely on this rule."
- **Reframes** (`World::reframe`, `World::carry`): F4's link algebra through the common ancestor, with spinning body
  links at the stated tick (F5 §2.4); a reframe increments the membership epoch and the ship's own frame epoch.
- **The register** (`docs/04-persistent-universe.md` §4, row "128 m interest cells"): replaced by frame-dependent
  interest, "quantum progress along the route with explicit arrival crossings"; the 27-cell neighbourhood row is
  deferred to Phase 3 and stays deferred (F0, row F6).

## 2. The client's quantum drive (what the reference shows)

The fitted drives on the route use the legacy component (`SCItemQuantumDriveParams`), implemented by
`CSCItemQuantumDrive` (not the `_NEW` component, which reads `SCItemQuantumDriveParams_NEW`).

### 2.1 States

The drive's state names (`StarCitizen.exe 4.10.201.48085 sub_1455cd770`): Off, Idle, Aligning, Pre_Ramp_Up, Ramp_Up,
Flight_In_Progress, Ramp_Down, Post_Ramp_Down, End_Travel, Abort, Cooldown. Spooling and calibration are tracked
beside the state (`QuantumTravelPreparationStates`, `spoolStates`, `calibrationStates`; the events
`ShipQuantumDriveSpoolingStarted`, `ShipQuantumCalibrationStarted`, `…CalibrationStalled`, `…TriedSpoolingInCooldown`,
`ShipStartedQuantumTravel`, `ShipEndedQuantumTravel`, `ShipAbortedQuantumTravel`, `sub_142cefd60`). While travelling,
the envelope's segment selects the state: segments 1 to 5 map to Ramp_Up, Flight_In_Progress, Ramp_Down,
Post_Ramp_Down and End_Travel, and an invalid envelope aborts (`sub_1455a1420`).

### 2.2 The travel envelope (Sourced)

At departure the client builds a **travel envelope** (`CTravelEnvelope`): five segments, each with a start and end
point, a duration and a distance, along the straight line from the start to the arrival point
(`sub_144dd46f0`, the linear shape `sub_144dd3dd0`). Position is a **function of the time since departure**: the
segment containing that time is evaluated in closed form (`sub_144dd5950`), so progress is along a route, never
through space. With the profile `(D, A₁, A₂, E)` = (`driveSpeed` × the drive's speed multiplier, `stageOneAccelRate`,
`stageTwoAccelRate`, `engageSpeed`) (`sub_144d8fb80`), the start speed `v₀`, and the route length `L`:

1. **Stage one** (Pre_Ramp_Up): constant acceleration `A₁` from `v₀` to `E`: `T₁ = |E − v₀| ÷ A₁`,
   `d₁ = ½A₁T₁² + v₀T₁`. Evaluated as `s = |½at² + v₀t|` (`sub_144db5110`).
2. **Stage two** (Ramp_Up): the acceleration rises linearly from `A₁` to `A₂` while the speed rises from `E` to `D`:
   `T₂ = 2(D − E) ÷ (A₁ + A₂)`, jerk `J = (A₂ − A₁) ÷ T₂`, `d₂ = ½A₁T₂² + ET₂ + JT₂³⁄6` (`sub_144db4f80`).
3. **Cruise** (Flight_In_Progress): `d₃ = max(L − 2d₁ − 2d₂, 0)` at `D`, `T₃ = d₃ ÷ D`.
4. **Ramp_Down**: stage two mirrored in time. The segment stores its endpoints reversed and is evaluated with the time
   remaining, so the speed falls from `D` to `E` exactly as it rose.
5. **Post_Ramp_Down**: stage one mirrored: from `E` back to `v₀` over `T₁` and `d₁`. (Its start is the Ramp_Down
   end and its end the arrival point; its stored distance `d₁` and duration `T₁` admit only the mirrored law. The
   sign of its acceleration was not read at instruction level: **inferred**.)

**Short routes.** If `2d₁ > L`, stage one ends where `½A₁t² + v₀t = L ÷ 2` (the smallest positive root) and the peak
speed is reached there; else if `2d₁ + 2d₂ > L`, stage two ends where its distance is `(L − 2d₁) ÷ 2` (the smallest
non-negative root of the cubic, `sub_144daeca0`). Either way the profile stays symmetric about the route's midpoint.

**What follows:** the speed profile is symmetric, the arrival speed equals the departure speed `v₀`, and the trip time
is a function of `L` and the profile alone.

**The start speed `v₀`** is a float read from the vehicle's IFCS component at departure (`PrepForQT`,
`sub_14562c220`, the component returned by the vehicle's IFCS accessor, `sub_1455f9540`): the middle component of a
three-float vector, which is the forward (Cry Y) component of what is most plausibly the controller's local velocity.
The vector's meaning is inferred, so the reading is **Declared** (§6.3).

### 2.3 The arrival point (Sourced, with one declared part)

`CalculateDesiredArrivalPoint` (`sub_1455a1b50`): the target point is the destination's position; the arrival point
lies on the line from the target toward the ship, at the target's **arrival distance** from it. The client then adds a
random lateral offset perpendicular to that line, scaled by `v_qdrive.maxArrivalDelta` and reduced when the arrival
radius is below `v_qdrive.maxArrivalDistanceForDelta` ("How far offset of the direct target we will arrive. Used to
reduce collisions", `sub_142ec35a0`). F6 omits the random offset (**Declared**, §6.1). That the arrival distance is
the record's `arrivalRadius` is **inferred**: it is the only matching field, and the client's own warning compares
"the arrival radius" of a body with its interior grid radius (`sub_1455e3c30`).

### 2.4 Spool, calibration, restrictions, cooldown

- **Calibration** (`UpdateCalibration`, `sub_14567c030`). Runs while the drive is Idle or in Cooldown, with spooling
  started (or, under `v_qdrive.calibrate_after_spool`, finished), and not while the ship is "within atmosphere"
  (below). Per update:
  - the **requirement** is `minCalibrationRequirement + (max − min) × clamp(distance ÷ range, 0, 1)`, where the range is
    a drive field at offset 372 of the drive's parameters, **inferred** to be `jumpRange` (the arrival-point code caps
    the target distance by the same field). The route drives' `jumpRange` is the f32 maximum, so their requirement is
    the minimum;
  - `θ` is the angle between the ship's forward axis and the direction to the target;
  - `θ ≤ calibrationProcessAngleLimit`: progress grows by `cos θ × calibrationRate × dt × p`, `p` a power ratio, capped
    at the requirement; calibration completes when progress reaches it;
  - `process < θ ≤ calibrationWarningAngleLimit`: progress stalls (the warning);
  - `θ > calibrationWarningAngleLimit`: calibration is reset.
- **Spool**: `spoolUpTime` is read into the drive's spool timer (`class_148aaf098__vf217`). The spool's progress law
  was not traced: **Declared** linear in time (§5.1). Spooling during cooldown is refused
  (`ShipQuantumDriveTriedSpoolingInCooldown`).
- **Restrictions** (failure flags, `sub_1455deec0`, `class_148aaf098__vf239`, `__vf240`, `sub_1455fbf10`): out of
  fuel, insufficient fuel or power, towed, towing too heavy, near a jump point, within an interdiction field,
  **docked**, **within an enclosed structure**, and **within atmosphere**: the ship's distance from its zone body's
  origin is below that body's "planet size" (`sub_1455fbf10`), which is the body's **obstruction radius** (the same
  value is "the obstruction radius" of a spline jump, `sub_1456259e0`). Hurston's is 1,008.9 km, so the 1,050 km
  arrival point is outside it. Obstructed paths are refused (`ShipQuantumTravelObstructed`, `ExecuteQuantumRaycast`
  against quantum obstacle entities, which the world section does not carry: **Declared** substitute, §4.4).
- **Abort**: the abort cooldown is `cooldownTime × clamp(speed ÷ (driveSpeed × multiplier), 0, 1)`
  (`sub_145651dc0`), and the envelope switches to an emergency state (`m_EmergencyState`). The emergency motion was
  not traced: **Declared** (§6.6).
- **Surface destinations** are reached by a **spline jump** that requires the ship to be inside the body's zone
  ("Attempting to spline QT to %s on the surface of %s but the ship is not in %s's zone… This radius should always be
  larger than the arrival radius of the planet/moon", `sub_1455e3c30`), along a path around the obstruction sphere
  (`CTravelEnvelope::PopulateSpline`, `sub_144dc7280`) with the `splineJumpParams` profile. PR 3 (§18).

## 3. The quantum section (kind 6, PR 1)

**Why a kind of its own.** F0 put the quantum drive in kind 3 "while the reference model is supported" and planned a
kind of its own when the reference model retires. The calibration fields are missing from kind 3, and adding them as
flight schema 3 would change the flight models' required pair and tags (`REF`/`SUB` version 3) for data neither model
reads. So F6 moves now: kind 6, schema 1, owned by F6, required of every ship by the ruleset independently of the
flight model. F2's `Flight::quantum` stays in kind 3, carried and unread by the rules, until a flight schema revision
removes it (§15).

**Wire** (F2's container rules: a section `{kind: 6, schema: 1, id, payload}`, fixed-width little-endian bincode 1,
decoded exactly; the id is the ship's asset id, as the vehicle and flight sections'):

```text
QuantumSection {
    drive: String, tank: String,            // EntityClassDefinition names (F2's join)
    normal: Profile, spline: Profile,       // params, splineJumpParams
    jump_range: u32,                        // f32 bits
    disconnect_range_mm: i64,               // F2's conversion
    quantum_fuel_requirement: u32,          // f32 bits, carried
    heat: [u32; 5],                         // QuantumDriveHeatParams, record order, f32 bits, carried
    tank_capacity_uscu: i64,                // F2's conversion
}
Profile {
    drive_speed_mm_s, engage_speed_mm_s: i64,             // F2's conversion (mm/s)
    stage_one_accel_mm_s2, stage_two_accel_mm_s2: i64,   // F2's conversion (mm/s²)
    spool_up_us, cooldown_us, calibration_delay_us: i64,  // F2's conversion (µs)
    calibration_rate: u32,                                // f32 bits
    min_calibration_requirement, max_calibration_requirement: u32,
    calibration_process_angle_limit, calibration_warning_angle_limit: u32,   // degrees, f32 bits
    interdiction_effect_time: u32,                        // f32 bits, carried
    effects: [u32; 11],                                   // the VFX* and ShaderNode* leaves, record order, f32 bits, carried
}
```

- **Conversions.** Fields F2 already converts keep F2's units and rounding (half away from the f32 widened to f64);
  the archive test requires them equal to `Flight::quantum`'s. New leaves are raw `f32` bits, as F5 did for flight
  schema 2; the rules convert them once per asset at session creation (row F6-11).
- **Inventory.** Appendix A classifies every leaf of `SCItemQuantumDriveParams` and `SQuantumDriveParams` as Used,
  Carried or Excluded (with the reason). The archive test reads the record schema (`scviewer schema`) and checks the
  inventory both ways: every leaf of the schema is classified, every classified leaf exists.
- **Decoder rules** (uc-pack): every `f32` field finite; no trailing bytes; the converted integers in their F2 ranges.
  The rules' bounds are §9's, checked at session creation, not at decode.
- **Writer.** `scviewer-core/src/flight_data.rs`'s drive join (roles by `AttachDef.Type`, never by name) feeds a new
  `quantum_data` writer; `sim-pack` writes a ship's vehicle, flight and quantum sections under one id. A ship whose
  fitted item of type `QuantumDrive` is missing is an error naming the ship (no default drive).
- **Requirements.** `Requirements::of::<M>()` gains `(Quantum, 1)` for ships beside the model's pairs. A pack without it
  is refused at session creation with `UC_INCOMPATIBLE` (F0's planned test: "a test refuses an older pack (kind 3 only)
  against a ruleset that requires a quantum kind").
- **Re-written content.** `uc-pack/fixtures/` gains `quantum.json` (the Golem's values, both profiles); the toy bundle
  and every corpus bundle gain it; the prepared scenarios (`c2_hangar`, `golem_showcase`, `phase1_route`) are re-prepped
  (`UnrealCitizenEditor -run=SCPrepare`), and their digests change.
- **`docs/pu/simulation-pack.md`** gains the kind-6 row.

## 4. The state machine and orders (PR 2)

### 4.1 State

Each ship carries a `QuantumState` (canonical, hashed, checkpointed; §8.2):

| Field | Meaning |
|---|---|
| `state` | Idle 0, Spooling 1, Spooled 2, Transit 3, Cooldown 4 |
| `spool` | ticks spooled (Spooling and Spooled; 0 in the other states) |
| `target` | the selected destination's ordinal + 1 in the world section, 0 for none (always 0 in Transit and Cooldown: the leg holds its destination) |
| `target_tick` | the tick the target was selected (0 without a target) |
| `calibration` | progress, calibration ppm (§5.2); 0 in Transit and Cooldown |
| `cooldown_end` | the tick Cooldown ends (Cooldown only, else 0) |
| `sample` | the last stage-3q calibration sample, recorded for publication (review r2, finding 5): `requirement u64` (0 = no sample), `cos_ppm i32`, `flags u32` (bit 0 the delay elapsed, bit 1 inside an obstruction sphere); taken at every stage 3q of a ship with a target in Idle, Spooling or Spooled; all zero whenever `target = 0` |
| `leg` | Transit only: the route, its plan and its cut (§6) |

There is **no latched "calibrated" flag** (review r1, finding 6): whether the drive is calibrated is decided from the
current progress and the current requirement whenever it matters (§5.2, §7.1). The `sample` never decides anything:
Engage and stage 3q compute their own values; it exists so that a publication, including the first after a restore,
shows what the last stage 3q saw, although the model may have moved or turned the ship since. A created ship starts
Idle with every field 0. A destroyed ship's state goes with it.

### 4.2 Orders: `UC_QUANTUM` (21)

A pilot's order, under the same authority as F4's demand: the header names the ship incarnation; the payload names the
pilot and epoch; it is applied only when `(pilot, flight_epoch)` equals the ship's occupied pilot, else terminal
`STALE`. In a bound session the pilot must be the session's actor (`UcConfig.actor`).

| Payload field | Type (offset) | Meaning |
|---|---|---|
| `pilot` | `u64` (0) | actor id, non-zero |
| `flight_epoch` | `u64` (8) | the pilot's epoch |
| `action` | `u32` (16) | Spool 1, Unspool 2, Target 3, ClearTarget 4, Engage 5, Abort 6 |
| `destination` | `u32` (20) | Target only: the destination's ordinal in the world section; zero otherwise |

Every other byte of the 96-byte payload is zero. Admission refuses (`UC_BAD_COMMAND`) a zero pilot, an action outside
1–6, a non-zero destination with another action, and a non-zero tail. Every precondition is checked at execution, in
log order (F1), against the state the previous command left: a refused order is terminal `DENIED` with its refusal
code in the receipt (§4.4, §8.1); an applied one is `APPLIED` with result 0.

### 4.3 Transitions, with every field they set

A field not named keeps its value. "Calibration reset" is `calibration = 0` (event `QT_CALIBRATION_LOST` only when it
was non-zero). Order rows apply at stage 1; condition rows at the stage named.

| From | Order or condition | To | Fields set; events |
|---|---|---|---|
| Idle | Spool | Spooling | `spool = 0` |
| Spooling | stage 3q, `spool + 1 = spool_ticks` | Spooled | `spool = spool_ticks`; `QT_SPOOLED` |
| Spooling, Spooled | Unspool | Idle | `spool = 0`; calibration reset |
| Idle, Spooling, Spooled | Target `d` (also a retarget) | same | `target = d + 1`, `target_tick = k`; calibration reset (the stage 3q of the same tick takes the sample) |
| Idle, Spooling, Spooled | ClearTarget | same | `target = 0`, `target_tick = 0`, `sample` zero; calibration reset |
| Spooled | Engage, every check of §4.4 passing | Transit | `spool = 0`, `target = 0`, `target_tick = 0`, `calibration = 0`, `sample` zero, `leg` = the route and plan, `cut = 0`, `index = 0`; the departure (§7.1); `QT_DEPARTED` |
| Transit, `cut = 0`, `index < m₀ + c₀` | Abort | Transit, or Cooldown when `index = 0` | `cut = index + 1`; `QT_ABORTED`; at `index = 0` the drop-out below at once, in stage 1, and the ship is **settled** for the rest of the tick (§6.6, §7.3) |
| Transit, not cut | stage 6 of the leg's last tick, the arrival committing | Cooldown | `leg` cleared, `cooldown_end = k + T_cool`; `QT_ARRIVED` |
| Transit, not cut | stage 6 of the leg's last tick, the arrival refused | Cooldown | `leg` cleared, `cooldown_end = k + T_cool`; `QT_DROPPED` (§7.2) |
| Transit, cut | stage 6 of the cut leg's last tick (or stage 1 at `index = 0`) | Cooldown | `leg` cleared, `cooldown_end = k + T_abort`; `QT_DROPPED` |
| Cooldown | stage 3q of tick `k = cooldown_end` | Idle | `cooldown_end = 0`; `QT_READY` |

- `T_cool` and `T_abort` are §5.3's, each at least 1, so `cooldown_end > k`; the sum cannot overflow (§9, "Tick and
  counter arithmetic").
- Everything not in the table is refused with its code (§4.4); a refused order changes nothing.
- **No row assumes an empty field it does not check** (review r2, sweep): Spool leaves Idle only, where `spool = 0`;
  Engage leaves Spooled only, where no leg exists; Abort requires `cut = 0` (a second Abort is refused, code 19); a
  retarget overwrites `target` and `target_tick` and resets progress; Unspool keeps `target`, `target_tick` and the
  sample (calibration simply stops, §5.2); a ship in Transit cannot leave its route frame other than by its own
  arrival or drop-out, because command reframes of it are denied and F5 skips it (§7.3).
- **After cooldown the drive is Idle, unspooled, without a target (Declared).** The client's spool flags were not
  traced past cooldown; a ship must spool again.
- **The pilot.** Orders need the pilot; the drive's progress and a leg do not. A pilot change, a lease loss or an
  unpiloted ship leaves the state as it is: spooling and calibration continue, a leg completes.

### 4.4 Refusal codes

| Code | Name | When |
|---|---|---|
| 1 | `NOT_SPOOLED` | Engage outside Spooled |
| 2 | `NO_TARGET` | Engage without a target |
| 3 | `NOT_CALIBRATED` | Engage with `calibration` below the **current** requirement (§5.2) |
| 4 | `IN_COOLDOWN` | any order but Abort during Cooldown (the client's `TriedSpoolingInCooldown` for Spool) |
| 5 | `IN_TRANSIT` | any order but Abort during Transit |
| 6 | `UNKNOWN_DESTINATION` | Target with an ordinal beyond the world's destinations, or in a session without a world section |
| 7 | `WITHIN_OBSTRUCTION` | the ship lies strictly inside the obstruction sphere of its nearest body ancestor (below; the client's "within atmosphere", §2.4) |
| 8 | `ENCLOSED` | the ship's frame or any of its ancestors is an `Interior` frame (the client's "within an enclosed structure") |
| 9 | `DOCKED` | the ship's frame is a ship frame: it is carried by another ship (the client's "docked") |
| 10 | `AT_DESTINATION` | the ship lies within the destination's arrival radius of its marker (§6.1) |
| 11 | `MOVING_DESTINATION` | the marker is not fixed in the route frame (§6.1); PR 3 lifts it for surface destinations |
| 12 | `OBSTRUCTED` | the straight path passes within an obstruction sphere (§6.2) |
| 13 | `ROUTE_BOUNDS` | a route or plan quantity leaves §9's engage-time bounds |
| 14 | `REFRAME` | the departure reframe is refused (any denial F4's reframe can give: the admitted range, the link check, the angular rate, the depth limit, an exhausted epoch) |
| 15 | `NOT_IN_TRANSIT` | Abort outside Transit |
| 16 | `BRAKING` | Abort when `index ≥ m₀ + c₀`: the next tick brakes |
| 17 | `WRONG_SPOOL_STATE` | Spool outside Idle; Unspool outside Spooling and Spooled |
| 18 | `NOT_ALIGNED` | Engage while the **current** angle to the target exceeds the process limit (`cos_ppm < c_process`, §5.2) |
| 19 | `ALREADY_ABORTED` | Abort when the leg already has a cut (review r2, finding 1) |

**Checks per action, in this order; the first that fails is the receipt's code:**
- Spool, Unspool: 5, 4, 17. Target: 5, 4, 6. ClearTarget: 5, 4.
- Engage: 5, 4, 1, 2, 3, 18, 9, 8, 7, 11, 14, 10, 13, 12. Codes 3 and 18 are evaluated at stage 1 from the pose the
  previous command left, at `q(k − 1)`, with §5.2's arithmetic (review r1, finding 6). Code 14 computes the departure
  reframe without committing it; 10, 13 and 12 use its result (§7.1).
- Abort: 15, 19, 16. A second Abort in the same batch as an `index = 0` Abort finds the ship in Cooldown (15); a
  second Abort on a later tick finds the cut (19), whether the leg is still on its ramp or already braking.

**The plumbing these tests need.**
- `ContentFrame` gains `kind: Option<uc_pack::world::FrameKind>` from the world section (`None` for environment-only
  bundles): refusal 8 tests `Interior`.
- `Content` gains `destinations()`: per destination, its content frame, its marker in s-units, its radii in µm and its
  record GUID, admitted at session creation (§9).
- **The nearest body ancestor's obstruction sphere** (refusal 7, and §5.2's calibration condition; review r1, finding
  11): the ship's nearest ancestor that is a body frame `B`; the sphere is centred on **`B`'s origin** (the client
  measures the distance "from origin", §2.4) with the **largest** obstruction radius among the destinations whose frame
  is `B` (several are admitted). The ship's position is carried up to `B` (positions only, the stage-1 snapshot) and
  tested against the open sphere with F3's containment arithmetic (per axis first, then squares). No body ancestor, no
  destination on it, or a radius of 0: the test passes.
- **Sourced flags we do not model** (out of scope, §17): fuel, power, towing, interdiction, jump points.
- Codes 7–9 follow the client's flags; their geometry is Declared (§14).

## 5. Spool, calibration, cooldown

Counted at **stage 3q**, a new step that runs for every ship not in Transit, after stage 2 and before the model step
(§7.3), from the stage-1 snapshot.

### 5.1 Spool

- `spool_ticks = max(1, round_half_away(spool_up_us × 60 ÷ 10⁶))` (row F6-10), from the `normal` profile.
- Each tick in Spooling: `spool += 1`; at `spool = spool_ticks` the state becomes Spooled in the same tick.
- An order applied at stage 1 of tick `k` takes effect in tick `k`'s stage 3q: Spool at tick `k` counts tick `k` as the
  first spooled tick.
- **Declared:** the spool progresses linearly in time, one tick per tick (the client's law was not traced).
- Golem: 5,300,000 µs → 318 ticks.

### 5.2 Calibration

Progress is counted in **calibration ppm**: one calibration unit of the record (`calibrationRate` is units per second)
is 10⁶.

- **Per-asset integers** (once at session creation, row F6-11): `rate_ppm`, `min_ppm`, `max_ppm` from the f32 bits;
  the angle limits as cosines `c_process = round_half_away(10⁶ cos(θ_p · π ÷ 180))` and `c_warning` likewise, in
  binary64 with `libm::cos`, in that operation order. Admission (§9) requires `1 ≤ min_ppm ≤ max_ppm` and
  `0 ≤ θ_p ≤ θ_w ≤ 90°`, so the requirement is never 0 and `c_warning ≥ 0` (review r1, finding 6). Golem: `rate_ppm`
  1,000,000,000; `min_ppm` 5,000,000,000; `c_process` 996,195; `c_warning` 990,268.
- **Delay (Declared):** progress starts `delay_ticks = round_half_away(calibration_delay_us × 60 ÷ 10⁶)` ticks after
  the target was selected: in tick `k` only when `k − target_tick ≥ delay_ticks` (a difference, never a sum, so a
  Target near the last representable tick cannot overflow; `k ≥ target_tick` always; review r2, finding 7). The
  field's name says "delay"; where the client applies it was not traced. Golem: 90 ticks.
- **When it runs** (Sourced conditions, §2.4): state Spooling or Spooled, a target, the delay elapsed, and the ship not
  strictly inside its nearest body ancestor's obstruction sphere (refusal 7's test). In Cooldown it does not run
  (**Declared**: the client allows it there, but our cooldown has no spool, which the client also requires).
- **The angle** `cos_ppm`. `M_p` is the target's marker carried into the ship's parent frame (positions only, the
  stage-1 snapshot, `q(k − 1)` for spinning links, F5 §2.4). `w = M_p − p` in s-units; `w′ = w >> σ_w` with
  `σ_w = max(0, bitlen(max |wᵢ|) − 60)` (arithmetic shift); `f` the first column of the ship's quantised matrix
  (row 5): body +X, the forward axis, in the parent frame. Then
  `cos_ppm = clamp(round_half_away(10⁶ (f · w′) ÷ (2³⁰ ⌊√(Σ w′ᵢ²)⌋)), −10⁶, 10⁶)` (row F6-12), and 0 when `w′ = 0`.
  The clamp matters only for a marker a few s-units away (the floor root of a tiny `|w′|` can be well below it), where
  Engage is refused anyway (10). Since the arrival point lies on the segment from the ship to the marker (§6.1), the
  direction to the marker is the direction to the arrival point.
- **The requirement** (row F6-13, binary64): `distance_m = (⌊√(Σ w′ᵢ²)⌋ · 2^σ_w) ÷ 3.6 × 10⁹`; `ratio =
  min(max(distance_m ÷ jump_range, 0), 1)` with `jump_range` the f32 widened; `requirement = min_ppm +
  round_half_away((max_ppm − min_ppm) × ratio)`, in `[min_ppm, max_ppm]`. For the route drives (`jumpRange` the f32
  maximum) it is `min_ppm`.
- **Progress** in tick `k`, by the current `cos_ppm` (the three bands are disjoint and cover every value):
  - `cos_ppm ≥ c_process`: `calibration = min(calibration + round_half_away(rate_ppm × cos_ppm ÷ (60 × 10⁶)),
    requirement)`; the increment is non-negative because `cos_ppm ≥ c_process ≥ 0` (Sourced law: cos θ × rate × dt;
    the power ratio is **Declared** 1, full power);
  - `c_warning ≤ cos_ppm < c_process`: unchanged (stalled);
  - `cos_ppm < c_warning` (beyond the warning angle, including every angle beyond 90°): reset.
  - `QT_CALIBRATED` when a step makes `calibration ≥ requirement` from below.
- **The sample** (review r2, finding 5). Every stage 3q of a ship with a target in Idle, Spooling or Spooled computes
  the requirement and `cos_ppm` as above (in Idle too, for display; progress only in Spooling and Spooled) and the
  obstruction test, and records them in `sample` with the delay bit. A ship without a target, or in Transit or
  Cooldown, has `sample` zero. The publication reads only `sample` and the stored progress (§8.1), so it is the same
  after a restore as before it.
- **At Engage** (codes 3 and 18): the requirement and `cos_ppm` are recomputed at stage 1 from the pose the previous
  command left; Engage needs `calibration ≥ requirement` and `cos_ppm ≥ c_process` **now**. A ship that drifted into
  the warning band after calibrating keeps its progress (the client's stall) but cannot depart until it is aligned
  again; a ship that flew far enough to raise the requirement must calibrate the difference.
- Golem, aligned exactly: 16,666,667 per tick, 300 ticks (5 s); at 5° off-axis 16,603,250 per tick, 302 ticks.

### 5.3 Cooldown

- After a leg that was not cut (arrival or refused arrival): `T_cool = max(1, round_half_away(cooldown_us × 60 ÷
  10⁶))` (row F6-10). Golem: 864 ticks.
- After a cut leg: the client's abort scaling (§2.4), `T_abort = max(1, round_half_away(cooldown_us × 60 × u_abort ÷
  (10⁶ × D_v)))` (row F6-14). `u_abort` is the displacement of the last tick moved before the Abort order (§6.6), and
  `v₀` for an Abort at `index = 0`; `D_v` is the drive speed in v-units. `T_abort ≤ T_cool` because `u_abort ≤ D_v`.
- `cooldown_end = k + T`, `k` the tick the leg ended; Engage proved the sum representable (§9).

## 6. The leg

### 6.1 The route (exact s-unit geometry; review r1, finding 1)

A **route** is fixed at the Engage order, at stage 1 of tick `k₀`, from the stage-1 state (spinning links at
`q(k₀ − 1)`):
- **The route frame** `F` is the lowest common ancestor of the ship's frame and the destination's frame (F4's
  `carry` finds the same ancestor). Green Glade → Hurston: the star frame.
- **The marker** `M` is the destination's `marker_um` (× 3,600, exact) carried up into `F` (positions only).
- **Fixed in the route frame (refusal 11).** Consider the frames on the path from `F` (exclusive) down to the
  destination's frame (inclusive). `M` is fixed in `F` when none of them spins, or when exactly one spins and it is
  the destination's frame itself with `marker_um = 0` (a spinning frame's origin does not move in its parent). Then
  `M` is the same at every tick, which restore relies on (§8.2). Hurston's marker is Hurston's origin, so the route
  qualifies; Lorville's marker below a spinning Hurston, seen from the star frame, does not (PR 3).
- **The start** `S` is the ship's position carried into `F` (the departure reframe's result, §7.1).
- **The radius test, exact** (refusal 10). `d = S − M` and `R = 3,600 r` in s-units (`r` the arrival radius in µm,
  `1 ≤ r ≤ 2⁵⁰`, so `R < 2⁶²`). Refused when `Σ dᵢ² ≤ R²`, computed exactly in 256-bit integers (`|dᵢ| < 2⁷⁴` by §9's
  engage bounds, so the sum is below 2¹⁵⁰). No coordinate is rounded before this test.
- **The arrival point** `A` (Sourced line, Declared lateral offset 0; row F6-6):
  - `σ = max(0, bitlen(max |dᵢ|) − 62)` and `d′ = d >> σ` (arithmetic shift, so `|d′ᵢ| < 2⁶²`, and
    `max |d′ᵢ| ≥ 2⁶¹` when `σ > 0`);
  - `ρ = ⌊√(Σ d′ᵢ²)⌋` (the sum below 3 · 2¹²⁴, in `u128`);
  - `Aᵢ = Mᵢ + round_half_away(R · d′ᵢ ÷ ρ)` (the product below 2¹²⁴).
- **Its error, bounded.** Let `A* = M + R d ÷ |d|`, the exact point. With `d′ = d ÷ 2^σ − f`, `0 ≤ fᵢ < 1`:
  `|A − A*| ≤ R ÷ ρ + 2√3 R ÷ |d ÷ 2^σ| + √3 ÷ 2` s-units (the floor square root, the shift's change of direction, the
  three roundings). When `σ = 0` the shift term is 0 and `R < |d|`, `ρ ≥ |d| − 1`, `|d| > R ≥ 3,600`, so
  `|A − A*| < 1.0003 + 0.867 < 1.87` s-units. When `σ > 0`, `|d ÷ 2^σ| ≥ 2⁶¹` and `ρ ≥ 2⁶¹ − 1`, so
  `|A − A*| < 2.000001 + 6.93 + 0.867 < 9.8` s-units. **`ε_A = 10` s-units (2.8 nm)** bounds every case; the tests
  compare with a 256-bit rational oracle.
- **The route vector** `Δ = A − S` (exact). **The route length** `L = ⌊√(Σ (Δᵢ >> τ)²)⌋ · 2^τ`,
  `τ = max(0, bitlen(max |Δᵢ|) − 62)`. `L` is the denominator of progress: the arrival is exact whatever `L` is, and
  `L` only scales the distance moved along the line per route unit, by `|Δ| ÷ L`.
- **Its error** (review r2, finding 4). With `Δ >> τ = Δ ÷ 2^τ − g`, `0 ≤ gᵢ < 1`: `| |Δ| − L | < 2^τ (1 + √3)`
  absolutely. Relatively: when `τ > 0`, `|Δ ÷ 2^τ| ≥ 2⁶¹`, so `| |Δ| ÷ L − 1 | < 1.4 · 2⁻⁶⁰`; when `τ = 0` the shift
  is exact and only the floor root remains, `0 ≤ |Δ| − L < 1`, so `| |Δ| ÷ L − 1 | < 1 ÷ L`. A short diagonal route
  shows why the relative bound needs `L` large: `Δ = (−1, −1, 0)` gives `L = 1` for a length of `√2`.
- **The shortest route** (refusal 13): `L ≥ 2²⁰` s-units (291 µm), so the relative error of `L` is below `2⁻²⁰`
  (one ppm) for every admitted route, and the plan's speeds hold along the line to that precision. A shorter "jump"
  is a sub-tick hop with no meaning for the client's envelope; the ship flies it.
- **Identity.** A route is `(destination ordinal, F, S, A)`; with the drive's profile and `v₀` it determines the plan.
  Nothing about the space between `S` and `A` enters the rules: no cells, no membership along the way.

### 6.2 The path obstruction test (Declared)

The client refuses obstructed paths by a raycast against quantum obstacle entities, which the world section does not
carry. F6 substitutes the destinations' **obstruction spheres**:
- every destination `o` with `obstruction_radius > 0`; its centre `C_o` is its frame's origin when that frame is a
  body (as refusal 7), else its marker; carried into `F` at `q(k₀ − 1)`;
- skipped when `S` lies inside it: the client checks for obstacles ahead, and a ship leaving a station's sphere must be
  able to jump (Green Glade's exterior pad lies inside its 8 km sphere);
- otherwise refusal 12 when the closed segment `[S, A]` comes strictly closer than `r_o` to `C_o`.

**The predicate is defined on micrometre points:** `S`, `A`, `C_o` rounded half away to µm (row F6-6); then exactly,
with `w = C − S`, `d = A − S`:
- `w · d ≤ 0`: the nearest point is `S`, compare `|w|² < r²` (and "inside", for the skip, is the same test);
- `w · d ≥ d · d`: the nearest point is `A`, compare `|C − A|² < r²`;
- otherwise compare `|w|²|d|² − (w · d)² < r²|d|²` in 256-bit integers (each square below 2¹²⁶ by §9).

A path closer to a sphere's surface than about 2 µm may be decided either way relative to the exact geometry; the
rounded predicate is the rule, deterministic on both targets. On the route: Hurston's sphere (1,008.9 km) is passed
at the arrival point, 1,050 km from its centre; Green Glade's contains `S`; Lorville's radius is 0.

### 6.3 The start speed (Declared reading of a Sourced field)

`v₀` is the ship's forward speed at the Engage order: `(Rᵀ u)ₓ` (row 6 of F4: the parent velocity rotated into the
body frame, half away), in v-units, clamped to `[0, E_v]`. The client reads the forward component of its IFCS vector
(§2.2); the clamp keeps stage one's law in its admitted direction (a ship flying backwards departs from rest).

### 6.4 The plan: the client's envelope on the tick lattice

The motion lattice is exact under integer acceleration: a per-tick displacement `u` (s-units) is a velocity of `u`
v-units. The plan is the client's envelope with its breakpoints moved to whole ticks:
- **Units.** `D_v = 60,000 · D_mm`, `E_v = 60,000 · E_mm` (v-units); `a₁ = 1,000 · A₁_mm`, `a₂ = 1,000 · A₂_mm`
  (µm/s², v-units per tick); `v₀` as §6.3.
- **Speeds in closed form** (review r2, finding 3). The ramp is defined by its speeds `v(i)`, `i = 0 … n₁ + n₂`, each
  computed from `i` alone; its accelerations are their differences `a(i) = v(i) − v(i − 1)`.
- **Stage one** (row F6-2): `n₁ = ⌈(E_v − v₀) ÷ a₁⌉` (0 when `v₀ = E_v`); `v(i) = v₀ + i a₁` for `i < n₁` and
  `v(n₁) = E_v`. Its last acceleration is the remainder `(E_v − v₀) − (n₁ − 1) a₁`, in `(0, a₁]` by the ceiling: a
  clamp to the stage's end speed, never negative, never above `a₁`.
- **Stage two** (rows F6-3, F6-4): `n₂ = max(1, round_half_away(120 (D_mm − E_mm) ÷ (A₁_mm + A₂_mm)))`, which is
  `60 T₂` rounded. With `K = D_v − E_v`, `G(j) = 2 A₁_mm n₂ j + (A₂_mm − A₁_mm) j²` and `H = n₂² (A₁_mm + A₂_mm)`:

  ```
  v(n₁ + j) = E_v + round_half_away( K · G(j) ÷ H ),   j = 0 … n₂
  ```

  `K G(j) ÷ H` is the exact speed of the client's linearly changing acceleration from `A₁` to `A₂`, scaled so that the
  ramp spans exactly `n₂` ticks. **Rounding the cumulative speed, never the per-tick increment**, gives:
  - the exact endpoint, `G(n₂) = H`, so `v(n₁ + n₂) = D_v` with no residual;
  - non-negative accelerations for every admitted profile, including a falling one (`A₂ < A₁`): `G` increases with
    `j` on `[0, n₂]` (its per-tick increment `2 A₁ n₂ + (A₂ − A₁)(2j − 1) ≥ A₁ + A₂ (2n₂ − 1) > 0`), and rounding
    half away is monotone, so `v` never decreases;
  - each acceleration within one v-unit of the exact mean over its tick.

  (Round 1 rounded each increment and gave the last tick the residual; review r2 showed an admitted falling profile,
  `D` = 83,334, `E` = 0, `A₁` = 600, `A₂` = 1, where that residual is −122 v-units. Under the cumulative rule its last
  acceleration is +1,018.) The product `K · G(j)` reaches 2¹³⁶, so it is formed and divided in 256 bits (§11).
- **The ramp**'s distance is `P(i) = Σ_{t ≤ i} v(t)`.
- **The half** `m₀` is the largest `i ≤ n₁ + n₂` with `2 P(i) ≤ L` (0 when `2 v(1) > L`): the client's "accelerate
  to half the distance, then mirror" (§2.2 "Short routes") decided on whole ticks.
- **The plateau** (row F6-5; review r1, finding 2): `R = L − 2 P(m₀) ≥ 0`; `U = v(m₀)` when `m₀ = n₁ + n₂` (cruise at
  `D_v`), else `U = v(m₀ + 1)` (the next speed of the law, so `R < 2U`).
  - `R = 0`: **no plateau**, `c₀ = 0`, `q = 0`, `q₊ = 0`; nothing is divided.
  - `R > 0`: `c₀ = ⌈R ÷ U⌉` ticks (in `u128`, bounded by §9 before narrowing); `q = ⌊R ÷ c₀⌋`, `q₊ = R mod c₀`.
  - **The extra units are placed symmetrically** (review r2, finding 8). With `h = ⌊q₊ ÷ 2⌋`, plateau tick
    `p = 1 … c₀` moves `q`, plus 1 when `p ≤ h` or `p > c₀ − h` (pairs from both ends), plus 1 more when `q₊` is odd
    and `p = ⌈c₀ ÷ 2⌉` (the centre tick, or the first of the two centre ticks when `c₀` is even). These sets are
    disjoint because `q₊ < c₀`. No plateau tick exceeds `U` (`q + 1 ≤ U` whenever `q₊ > 0`, since `R ≤ c₀ U`).
- **The braking half** mirrors the ramp: its `t`-th tick moves `v(m₀ + 1 − t)`, for `t = 1 … m₀`.
- **The leg** is `N = 2m₀ + c₀` ticks; it moves exactly `2 P(m₀) + R = L`; the speed after its last tick is `v₀` (the
  mirror of `v(0)`). **Its displacement sequence is exactly symmetric**, except when `c₀` is even and `q₊` odd (then
  `R` is odd and no even-length symmetric sequence can sum to it): the single extra unit at plateau tick `c₀ ÷ 2` is
  then the only difference from the mirror, one v-unit at the plateau's centre.
- **Its peak** (review r1, finding 8) is the largest displacement it emits: `max(v(m₀), q + [q₊ > 0])`. On short
  routes the plateau can exceed `v(m₀)` (it is bounded by `U = v(m₀ + 1)`): the 30 km Golem leg peaks on its plateau at
  382,288 m/s, above `v(m₀)` = 343,746 m/s.
- **Computing it.** At the Engage order, by one pass over at most `n₁ + n₂ ≤ 2¹⁶` ramp ticks (§9); the plateau in
  closed form. Stored in the leg as `(n₁, n₂, m₀, c₀, q, q₊)`. During the leg every displacement is computed from the
  tick's number alone (a ramp or braking tick's speed by the closed form above, a plateau tick by the rule above), so
  each tick is O(1) and no running speed is kept.
- **Residuals are never left to one tick** (review r2, sweep): stage one's last acceleration is a bounded clamp in
  `(0, a₁]`; stage two rounds cumulative speeds; the plateau spreads its remainder symmetrically; progress (§6.5)
  carries its remainder exactly per axis, and the arrival lands on `A` by the invariant, not by a correction.

**Against the client's continuous law** (Appendix B; recomputed for revision r3 by a third, independent
implementation of these rules that emits every displacement and checks the non-negative accelerations, the exact
`D_v` at the ramp's end, the sum, the symmetry with its one allowed exception and the plateau cap, and integrates the
client's three branches; the PR's oracle recomputes them again):

| Leg | Plan `N` (ticks, s) | Client total | Plan peak | Client peak |
|---|---|---|---|---|
| Golem, Green Glade pivot → Hurston arrival point (1,287,994.655 km), from rest | 1,158 (19.300 s) | 19.271 s | 150,785,973 m/s | 151,145,167 m/s |
| Gladius, same | 1,177 (19.617 s) | 19.596 s | 150,897,886 m/s | 151,172,081 m/s |
| C2 (Kama: `E` = 190,000 km/s, stage one alone exceeds half the route), same | 2,086 (34.767 s) | 34.779 s | 73,968,975 m/s | 74,066,803 m/s |
| Golem, 10 Gm (full ramp, 2,083 plateau ticks at `D`) | 3,599 (59.983 s) | 59.964 s | 219,200,000 m/s | 219,200,000 m/s |
| Golem, 30 km (the peak on the plateau) | 8 (0.133 s) | 0.108 s | 382,288 m/s | 555,539 m/s |
| Review r2's falling profile (`A₂ < A₁`), 500 km | 371,108 (6,185.133 s) | 6,185.138 s | 83.334 m/s | 83.334 m/s |

**`a_max`** (review r2, finding 8) is the largest of the ramp accelerations next to the half that exist:
`a_max = max{ a(i) : i ∈ {m₀, m₀ + 1}, 1 ≤ i ≤ n₁ + n₂ }`. The set is never empty (`n₂ ≥ 1`): at `m₀ = 0` it is
`{a(1)}`, and after the full ramp (`m₀ = n₁ + n₂`) it is `{a(m₀)}`.

**The bounds, measured and gated.** Over 3,000 routes (log-uniform from 1 km to 40 Gm, the three route drives, `v₀`
from 0 to min(`E`, 300 m/s)), the plan's duration minus the client's lies in **[−1.00, +2.14] ticks**, and its peak
differs from the client's by at most **1.88 `a_max`**; 2,000 random admitted profiles (rising and falling
accelerations) satisfy every invariant above. The sources of the difference are the tick lattice's: stage one fills at
least a whole tick; the semi-implicit lattice (a tick moves its end speed) reaches half the distance up to half a tick
early; the plateau rounds up to whole ticks and caps its speed at `U` (a discontinuity at both of its edges of at most
`U − v(m₀)`, one tick's acceleration). The PR gates on **[−2, +3] ticks** and **3 `a_max`**, with the measured
extremes reported.

### 6.5 Progress along the route

The leg holds `travelled` (route s-units, `0 … L`), `index` (ticks moved, `0 … N_eff`) and a remainder `rem` per
axis, 0 at departure. A tick of the leg (stage 4q, §7.3):
1. its displacement `u` from the effective plan (§6.6) and the tick's number `n = index + 1`: a ramp tick (`n ≤ m`)
   `v(n)`; a plateau tick (`m < n ≤ m + c`) the plateau rule of §6.4 for `p = n − m` (always the **original**
   plateau's rule, with `c₀` and `q₊`); a braking tick (`n > m + c`, `t = n − m − c`) `v(m + 1 − t)`, `m` the
   effective half;
2. for each axis (row F6-7): `t = Δᵢ u + remᵢ`; `posᵢ += ⌊t ÷ L⌋`; `remᵢ = t mod L` (Euclidean);
3. `velᵢ = round_half_away(Δᵢ u ÷ L)` (row F6-8): the velocity along the line, within one v-unit of the tick's
   actual change of `posᵢ` (**Declared**: it is not the exact position change, so that it can be validated on restore
   without the previous position); orientation held, angular velocity 0; `travelled += u`; `index += 1`.

**Invariant:** `posᵢ = Sᵢ + ⌊Δᵢ · travelled ÷ L⌋` and `remᵢ = Δᵢ · travelled − L (posᵢ − Sᵢ)`. At `travelled = L`
the position is exactly `A`. Overflow: `max |Δᵢ| · max(peak, v₀) ≤ 2¹²⁶` is an engage-time bound (§9), and
`rem < L < 2⁷⁶`.

**No per-cell work.** A ship in Transit does, over its **whole tick** (stages 1–6, no order for it that tick): no
environment sample (stage 2 is skipped for it, §7.3), no gravity walk, no link walk, no containment test, no grid
crossing and no interest computation, whatever the speed or the distance; only step 1–3 above, and on the last tick
the arrival (§7.2). The test counts every one of these over the ship's tick (§12).

### 6.6 Abort (complete and restorable; review r1, finding 3)

- **Accepted** when the leg has no cut and `index < m₀ + c₀`: before any braking tick. Refused outside Transit (15),
  when a cut exists (19; review r2, finding 1: a cut is never replaced, so the effective plan always describes the
  distance and speeds already moved), and when the next tick would brake (16). An Abort in the same tick's stage 1 as
  its Engage has `index = 0`.
- **The cut** is recorded as `cut = index + 1` (0: not cut), and the leg keeps its **original** plan
  `(m₀, c₀, q, q₊)`. The **effective** plan follows from it:
  - `i = cut − 1 ≤ m₀`: `m = i`, `c = 0`: braking mirrors the ramp from `v(i)`;
  - `i > m₀` (on the plateau, after `i − m₀` plateau ticks): `m = m₀`, `c = i − m₀`: the plateau ticks already moved
    keep the original plateau's split (§6.4's rule with `c₀` and `q₊`, by each tick's number `p`), and braking starts
    at the next tick from `v(m₀)`; the cut plateau's own moves are not re-split, so a cut leg's profile is not
    symmetric (it is never required to be);
  - `N_eff = 2m + c` and the leg ends after `N_eff` ticks at `travelled = 2 P(m)` plus the plateau moved, always short
    of `L` (an abort is accepted only before braking, and `R > 0` whenever `c₀ > 0`).
  Without a cut, `m = m₀`, `c = c₀`, `N_eff = N`.
- **`u_abort`** (for §5.3) is the displacement of tick `i` of the original plan: `v(i)` on the ramp, the plateau tick's
  `q` or `q + 1`, and `v₀` for `i = 0`. It follows from the original plan and `cut`, so restore recomputes it.
- **At `index = 0`** the effective leg has no tick (`N_eff = 0`): the drop-out is committed at once in stage 1, after
  `QT_ABORTED`: Cooldown with `T_abort` from `u_abort = v₀`, `QT_DROPPED`. The ship is then **settled** for the rest of
  the tick (review r2, finding 2; §7.3): stages 2–6 do nothing for it (no sample, no stage 3q, no model step, no
  integration, no contact, no F5 crossing), so the published state of that tick has it exactly where the departure put
  it, in `F` at `S`, with the exit velocity and zero angular velocity. It is an ordinary ship in Cooldown from the next
  tick. Settled is a mark of the executing tick only; it never survives the tick, so no checkpoint holds it.
- **The drop-out** (`N_eff ≥ 1`): at stage 6 of the cut leg's last tick; no reframe; the ship stays in `F` at its exact
  position, with the exit velocity (§7.2) and zero angular velocity; `QT_DROPPED`; Cooldown with `T_abort`. From the
  next tick it is an ordinary ship in `F`, and F5's stage-6 rule applies to it.
- **Why this law.** The client switches the envelope to an emergency state whose motion was not traced; mirrored
  braking from the current speed is the plan's own law, keeps the arithmetic exact, and stops the ship. Trigger and
  consequence in §14.

## 7. Departure, arrival and the tick

### 7.1 Departure (stage 1, the Engage order)

Checked in §4.4's order; then, as one atomic change:
1. `v₀` (§6.3), from the ship's state before the reframe.
2. **The departure reframe** into `F` with F4's `carry` at `q(k₀ − 1)`: position and orientation by the link algebra;
   the membership epoch and the ship's own frame epoch increment, as any reframe. When the ship's frame is already
   `F`, nothing is reframed and no epoch moves. A refused carry refuses the order (code 14) and changes nothing.
3. The ship's angular velocity becomes 0 and its orientation is held for the whole leg (**Declared**: no
   auto-alignment and no rotation in transit; Engage required the current angle within the process limit, code 18).
   The carried velocity is replaced by the leg's each tick.
4. The route (§6.1), the obstruction test (§6.2), the plan (§6.4) and the engage-time bounds (§9); any refusal undoes
   steps 1–3 (they are computed before anything is committed).
5. `state = Transit` with §4.3's fields; `QT_DEPARTED`.

The leg's first tick moves at stage 4q of the same tick `k₀`; its last tick is `k₀ + N_eff − 1`.

### 7.2 Arrival (stage 6 of the last tick of a leg that was not cut)

The leg ends at `A` exactly. **The arrival reframe** carries the ship from `F` down to the destination's frame `D` at
`q(k)` (F5 §2.4's convention for stage 6), as **one** frame change:
- **position** by the link algebra (`down` positions, F4 row 9), **orientation** composed down the links;
- **velocity: the exit velocity** `eᵢ = round_half_away(v₀ Δᵢ ÷ L)` (row F6-8), rotated down each link with
  `rotate_t` and **no `Ω × r` term** (row F6-9; **Declared**: the client moves the ship in its zone's coordinates, so
  it leaves quantum at `v₀` relative to the destination's frame; at Hurston's 1,050 km the dropped term is 739 m/s);
- **angular velocity** 0.

**Grid membership, checked on the carried position** (review r1, finding 10). For every body frame `B` on the path
from `F` (exclusive) down to `D` (inclusive), the carried position in `B`'s coordinates must lie in `B`'s grid sphere,
by F3's closed containment arithmetic. Admission (§9) makes this hold with a margin: for every body ancestor `B` of a
destination's frame (inclusive), `|marker in B| + arrival radius + h ≤ r_B`, with `h = 1 m` (F5's exit band), the
marker carried into `B` at the epoch orientation. `h` exceeds `ε_A` (10 s-units) plus the reframe's error (F5 §2.4:
below 0.39 m per spinning link at the 2⁴⁸ µm grid cap; about 5 mm at Hurston); for destinations below more than two
spinning bodies the runtime check alone decides. **Nested bodies:** the arrival is one crossing however many body
grids it enters (Declared): one membership increment, one event, not F5's one crossing per level; F5's membership rule
by end position agrees with the result, because the arrival lies inside every body grid on the path, and inside none
of their exit bands.

**Success** (the reframe commits, every grid check passes; or `D = F`, where nothing is reframed and no epoch moves):
- the membership epoch and the ship's own frame epoch increment **once**;
- **exactly one `QT_ARRIVED`** for the leg, at that tick — the F0 witness;
- Cooldown with `T_cool`.

**Failure** (review r1, finding 7): the reframe is refused (the admitted range, the depth limit, an exhausted
membership or frame epoch) or a grid check fails:
- nothing is reframed and no epoch moves; the ship stays in `F` at `A` with the exit velocity, angular 0;
- **exactly one `QT_DROPPED`** for the leg, never a `QT_ARRIVED`;
- Cooldown with `T_cool` (the leg completed its motion).
- From the next tick the ship is an ordinary ship in `F`: F5's stage-6 crossings apply to it, **unevented** (F5 emits
  no crossing events, and F6 adds none for them). A clearable cause (the depth limit, while a ship carried in it leaves)
  lets F5's entry commit on a later tick; a **permanent** cause (an exhausted epoch: an epoch never decreases) refuses
  F5's step on every later tick too, by F5's own refusal path, and the ship stays in `F` until it is destroyed or
  re-created. Both are tested separately.

**On the route** the Golem arrives 1,050 km from Hurston's centre, 50 km up, on the line from Green Glade, with
velocity `v₀` along that line; gravity there is 1.802 m/s² (F5 §3.2), which every route ship bears.

### 7.3 The tick (F0's order, with F6's steps)

| Stage | A ship not in transit | A ship in transit |
|---|---|---|
| 1 commands | orders (§4), departure (§7.1) | Abort; `UC_REFRAME` and `UC_THRUST` on it `DENIED`; `UC_DEMAND` latched as usual |
| 2 sample | F5 | **skipped** (review r1, finding 4): nothing is computed; the model is not stepped, so nothing needs it |
| 3q quantum | spool, calibration, cooldown (§5) | — |
| 3 model step | F4/F5 | **skipped**: the model state is unchanged; the actuation summary is set to zero (mode SCM, every fraction 0) |
| 4 integration | F4 | **4q**: the leg's tick (§6.5) replaces it; no gravity, no aerodynamics |
| 5 contact | F4 | **skipped** |
| 6 frame transitions | F5's crossings | the arrival or drop-out on the leg's last tick; otherwise **nothing**: F5's crossings are skipped for a ship in Transit |

- **Which column.** The column is decided by the ship's state when stage 1 ends: a ship that Engaged in this tick's
  stage 1 is in Transit (its leg's first tick moves at stage 4q). A ship **settled** in stage 1 (an `index = 0` Abort,
  §6.6) is in neither column: stages 2–6 skip it entirely for this tick (review r2, finding 2). No other stage-1
  transition changes how a ship is stepped in the same tick.
- **Queries.** `World::environment(entity, tick)` for a ship in Transit returns the vacuum sample (zero gravity, no
  atmosphere, zero wind) without computing anything (**Declared**: the transit has no environment), and
  `World::capabilities` answers from it. No other publication carries the sample.
- **Stage 6 on the last tick:** the arrival or drop-out replaces F5's step for that ship on that tick; F5's loop
  applies from the next tick.
- **Ships carried in a transiting ship's frame** ride along (F4's carried children); they are not in transit
  themselves, and their own samples walk their chains as usual (that work is theirs, not the transiting ship's).
- **Order.** Stage 3q runs per ship in persistent-id order, after stage 2 for all; each reads only its own state and
  content (and the stage-1 snapshot of its frame chain), so ids never change outcomes. Events are emitted in that
  order, after the stage-1 events.

## 8. Publication, ABI and encoding

### 8.1 ABI v3.3 (`UC_CAP_QUANTUM` = 32,768)

- **`UC_QUANTUM` = 21** with `UcQuantumOrder` (§4.2), 24 bytes used of the 96.
- **`UcQuantum`** (**104 bytes**, `UC_QUANTUM_SIZE_V3_0`), one per ship, entity id order, an optional publication array
  under F1's extension rule (buffers and publication v3.3 cover it together; mixed coverage is `UC_INVALID`):

  | Field | Type | Meaning |
  |---|---|---|
  | `size`, `version` | `u32` ×2 | |
  | `entity`, `generation` | `u64` ×2 | |
  | `state` | `u32` | §4.1 |
  | `phase` | `u32` | in Transit: stage one 1, stage two 2, plateau 3, braking 4; else 0 |
  | `destination` | `u32` | `target` (ordinal + 1), or the leg's destination + 1 in Transit |
  | `flags` | `u32` | from the stored `sample` only (review r2, finding 5): with a sample (`requirement ≥ 1`), bit 0 `calibration ≥ requirement`, bit 1 `cos_ppm ≥ c_process`, bit 2 `cos_ppm ≥ c_warning`, bit 3 the delay elapsed, bit 4 inside an obstruction sphere; bits 0–4 all 0 without a sample (no target, Transit, Cooldown); bit 5 the leg is cut (Transit only) |
  | `spool`, `spool_ticks` | `u32` ×2 | |
  | `calibration_ppm` | `u32` | `min(10⁶, ⌊10⁶ calibration ÷ requirement⌋)` with the sample's requirement; 0 without a sample |
  | `route_frame` | `u32` | `F` in Transit (which may be the root frame, 0); 0 otherwise, and meaningful only in Transit |
  | `departure_tick`, `arrival_tick`, `cooldown_end` | `u64` ×3 | `arrival_tick` = `k₀ + N_eff − 1` |
  | `travelled_mm`, `length_mm` | `i64` ×2 | `⌊travelled ÷ 3,600,000⌋`, `⌊L ÷ 3,600,000⌋` (row F6-15) |
  | `speed_mm_s` | `i64` | the last tick's displacement in mm/s, half away |

  Size: 8 + 16 + 8 four-byte fields (32) + 3 ticks (24) + 3 `i64` (24) = 104 bytes. Every field is a function of the
  stored state (and the content), never of a value recomputed from the end-of-tick pose, so a publication right after a
  restore equals the one before it.
- `UcBuffers` v3.3 (136 bytes: the quantum pointer, capacity and stride) and `UcPublication` v3.3 (136 bytes:
  `quantum_count` and a reserved word). Sizes published in the header; layout asserts in Rust and C.
- **Events** (`UcEvent`, codes from 64, after the command events of the tick, `actor` and `request_id` 0):
  `QT_SPOOLED` 64, `QT_CALIBRATED` 65, `QT_CALIBRATION_LOST` 66, `QT_DEPARTED` 67, `QT_ARRIVED` 68, `QT_ABORTED` 69,
  `QT_DROPPED` 70, `QT_READY` 71. `World::apply` (stage 1) and `World::advance` (stages 3q and 6) return them
  (`quantum::Event { entity, generation, code }`) in emission order; `Ruleset::CoreEvent` stays `Never`.
- **Refusal receipts** (review r1, finding 5; review r2, finding 6). A `DENIED` `UC_QUANTUM` receipt carries
  `result = (21 << 32) | code`, `code` in 1–19. The high word makes the value **self-describing**: a reader knows it is
  a quantum refusal code without the command. Every other receipt keeps F1's rule. **The checkpoint contract is
  amended with it, and validates only the representation:** `ucsim::checkpoint::terminal` accepts a non-zero
  `result` for an applied create (as now) **or** for a `DENIED` receipt whose `result` is exactly `(21 << 32) | c`
  with `1 ≤ c ≤ 19`; anything else is refused as today. A saved lane receipt does not record the kind of the command
  that produced it, so restore **cannot** and does not check that a tagged result came from a `UC_QUANTUM`; that
  property is the executor's (only the quantum order writes the tag), tested at execution, not at restore. The lane's
  latest receipt (`uc_lane_receipt`) returns the same words.
- `cbindgen` regenerates the C header; the game's records and the RPC snapshot gain the quantum view (it compiles and
  its corpus run equals `uc-bot`; presentation is F9's).

### 8.2 Registry encoding 4, checkpoint v6 (`UCN1CP06`)

Each ship row gains, after its model state, the `QuantumState` in this order (little-endian):
`state u32`, `spool u32`, `target u32`, `target_tick u64`, `calibration u64`, `cooldown_end u64`,
`sample_requirement u64`, `sample_cos i32`, `sample_flags u32`, `leg flag u32`, and when the flag is 1:
`route_frame u32`, `destination u32`, `departure_tick u64`, `start [i128; 3]`, `delta [i128; 3]`, `length i128`,
`v0 i64`, `n1 u32`, `n2 u32`, `m0 u32`, `c0 u32`, `q i64`, `q_plus u32`, `cut u32`, `index u32`, `travelled i128`,
`rem [i128; 3]`.

- 56 bytes always, plus 236 for a leg. The state hash covers it; the golden encoding test
  (`canonical_encoding_golden_bytes`) gains a ship in Transit, one with a cut leg and one with a sample, written from
  this specification.
- `UC_CHECKPOINT_MAX_BYTES` grows by 292 bytes per live entity (every ship in Transit); the published ceiling is
  re-derived. `RULES_VERSION` becomes 4.
- **Nothing outside it is needed to continue** (review r2, sweep): every value a later tick, event or publication reads
  is either stored here or a function of stored state and content (the plan from `v0` and `length`, every
  displacement from the tick's number, `u_abort` from the plan and `cut`); stage-3q values are recomputed each tick
  and their published copy is the stored `sample`; the settled mark (§6.6) lives only inside a tick.

**Restore validates every saved field that affects later motion, events or timing** (review r1, finding 9); any
failure refuses the checkpoint. For the checkpoint's tick `K`:
- **Every state:** `state ≤ 4`; the leg present exactly in Transit; `spool < spool_ticks` in Spooling,
  `= spool_ticks` in Spooled, 0 otherwise; `target ≤` the destination count, 0 in Transit and Cooldown;
  `target_tick ≤ K`, and `target_tick = 0` exactly when `target = 0`; `calibration ≤ max_ppm`, 0 in Transit and
  Cooldown; `cooldown_end > K` in Cooldown and 0 otherwise.
- **The sample:** all zero exactly when `target = 0`; otherwise `min_ppm ≤ sample_requirement ≤ max_ppm`,
  `|sample_cos| ≤ 10⁶`, `sample_flags` has only bits 0–1, and its delay bit equals `K − target_tick ≥ delay_ticks`
  (the obstruction bit and the cosine are records of the sample and cannot be recomputed from the end-of-tick pose; they
  are range-checked, not derived).
- **Transit, identity:** `destination` < the destination count; `route_frame` is the ship's frame and an ancestor of
  (or equal to) the destination's frame; the fixed-marker rule (§6.1) holds for them.
- **Transit, geometry:** `M` recomputed (it does not depend on the tick, §6.1); `A` recomputed from `start`, `M` and
  the radius by §6.1; `delta = A − start` and `length` its recomputed `L`, exactly; §9's engage bounds hold.
- **Transit, plan:** `v0 ∈ [0, E_v]`; `length ≥ 2²⁰`; `(n1, n2, m0, c0, q, q_plus)` equal their recomputation from the
  asset's profile, `v0` and `length`; `cut = 0` or `cut − 1 < m0 + c0`, and the effective `N_eff` follows (§6.6).
- **Transit, timing:** `departure_tick ≤ K`; `index = K − departure_tick + 1` (the leg moves every tick from its
  Engage tick); `1 ≤ index < N_eff` (a leg at its end would be in Cooldown); `departure_tick + N_eff − 1` and the
  cooldown that follows within `u64` (§9).
- **Transit, progress:** `travelled` equals the effective plan's distance after `index` ticks (one pass over at most
  `2¹⁷` ramp and braking ticks, the plateau in closed form); `0 ≤ remᵢ < length`; the ship's position
  satisfies `length (posᵢ − startᵢ) + remᵢ = deltaᵢ · travelled` exactly (256-bit); the ship's velocity equals
  `round_half_away(deltaᵢ u ÷ length)` for the last displacement `u`; its angular velocity is 0.
- **Malformed-checkpoint tests** change each field above by one unit (and each relation) and expect a refusal; round
  trips after Target, a retarget, ClearTarget, Unspool, an Abort on the ramp and on the plateau, and a drop-out replay
  equally, and the first publication after each restore equals the uninterrupted run's (§12).

## 9. Admission and engage-time bounds

**At session creation** (`Content::new`), per ship asset, from the quantum section's `normal` profile (PR 1 admits
the `spline` profile by the same rules; PR 3 uses it). A failure refuses the content with the ship, the profile and the
field named.

| Field | Admitted | Why |
|---|---|---|
| `drive_speed_mm_s` `D` | `1 ≤ D ≤ 2⁴⁶` | `D_v = 60,000 D < 2⁶²` |
| `engage_speed_mm_s` `E` | `0 ≤ E ≤ D` | stage two rises |
| `stage_one_accel_mm_s2`, `stage_two_accel_mm_s2` | `1 ≤ A ≤ 2⁴⁰` (in either order: a falling ramp is admitted) | `K · G(j)` below 2¹³⁶ and `H` below 2⁷³ (256-bit) |
| `n₁(v₀ = 0) + n₂` | `≤ 2¹⁶` ticks | the plan's pass and restore's check are bounded |
| `spool_up_us`, `cooldown_us`, `calibration_delay_us` | `0 ≤ t ≤ 2³²` µs | tick counts below 2²⁶; the abort cooldown's product below 2¹⁰⁰ |
| `calibration_rate` | finite, `> 0`, `rate_ppm ≤ 2⁴⁰` | progress per tick below 2⁶⁰ |
| `min_` / `max_calibration_requirement` | finite, `1 ≤ min_ppm ≤ max_ppm ≤ 2⁵⁰` | the requirement is never 0 (the published fraction divides by it) |
| `calibration_process_angle_limit`, `…warning…` | finite, `0 ≤ process ≤ warning ≤ 90` | `c_warning ≥ 0`: progress increments are never negative |
| `jump_range` | finite, `> 0` | the requirement's divisor |

Per destination (world section):

| Field | Admitted | Why |
|---|---|---|
| `arrival_radius_um` | `≥ 1`, `> obstruction_radius_um ≥ 0`, `≤ 2⁵⁰` | the arrival point is outside its own obstruction sphere; F3's sphere cap |
| every body ancestor `B` of the destination's frame (inclusive) | `|marker in B| + arrival radius + 1 m ≤ r_B` | §7.2's grid margin (the client's design rule, `sub_1455e3c30`, with F5's band) |
| `frame` | a content frame of the bundle | |

Several destinations may share a frame (review r1, finding 11): refusal 7 uses the largest obstruction radius among
them, and the path test uses every one.

**At the Engage order** (refusal 13, nothing committed; review r1, finding 2):
- `S`, `M`, `A` and every obstruction centre within `2⁶¹` µm of the route frame's origin per axis, so every difference
  is below 2⁶² µm (2⁷⁴ s-units) per axis;
- `L ≥ 2²⁰` s-units (§6.1; review r2, finding 4);
- `max |Δᵢ| · max(peak, v₀) ≤ 2¹²⁶` (one exact `u128` product): neither the progress step nor the exit velocity can
  overflow;
- **`N = 2m₀ + c₀ < 2³²`**, computed in `u128` before any narrowing (so `c₀`, `q₊`, `index` and `cut` fit `u32`); a
  slow drive on a long route is refused here, not wrapped. The slowest admitted drive (`D` = 1 mm/s) covers at most
  about 72 km in `2³²` ticks (2.27 years);
- **`k₀ + N − 1 + T_max < 2⁶⁴`**, `T_max` the larger of `T_cool` and the longest `T_abort` (at most `T_cool`): every
  tick the leg and its cooldown can reach is representable.

The route passes with room: its coordinates are below 2⁵⁴ µm, its product below 2¹¹⁸, and `N` = 1,158.

**Tick and counter arithmetic** (review r2, finding 7 and sweep). Every sum or difference of ticks and counters in this
brief, and why it cannot overflow:

| Expression | Where | Why it is safe |
|---|---|---|
| `k − target_tick ≥ delay_ticks` | §5.2 | a difference with `k ≥ target_tick`; no sum is formed, so a Target at any tick, up to the last, is safe |
| `spool + 1` | §5.1 | `spool < spool_ticks < 2²⁶` |
| `calibration + step`, then the cap | §5.2 | `calibration ≤ 2⁵⁰`, `step < 2⁶⁰`, in `u64` |
| `index + 1`, `cut = index + 1`, `N_eff = 2m + c` | §6.5, §6.6 | `index < N < 2³²` |
| `travelled + u` | §6.5 | `travelled + u ≤ L < 2⁷⁶` |
| `k₀ + N_eff − 1` (`arrival_tick`) and `cooldown_end = k + T` | §4.3, §5.3, §8.1 | the Engage bound `k₀ + N − 1 + T_max < 2⁶⁴`, with `N_eff ≤ N` and `T ≤ T_max` for every way a leg ends (arrival, refused arrival, drop-out, the `index = 0` drop-out at `k₀`) |
| `K − departure_tick + 1` | §8.2 restore | checked after `departure_tick ≤ K` |
| the host's `tick + 1` | F1 | unchanged (checked there) |

## 10. Rounding rows added to F4's and F5's tables

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F6-1 | `v₀ = (Rᵀu)ₓ`, clamped to `[0, E_v]` | Engage | F4 row 6 | `≤ E_v < 2⁶²` |
| F6-2 | `n₁ = ⌈(E_v − v₀) ÷ a₁⌉`; the last stage-one tick the exact remainder | Engage | ceiling; exact | `n₁ ≤ 2¹⁶` |
| F6-3 | `n₂ = max(1, 120 (D − E) ÷ (A₁ + A₂))` | Engage (and admission) | half away | `≤ 2¹⁶` |
| F6-4 | stage-two speeds `v(n₁ + j) = E_v + K G(j) ÷ H` (cumulative; accelerations are differences) | Engage, then per ramp and braking tick | half away, once per speed | `K G(j) < 2¹³⁶`, `H < 2⁷³` (256-bit) |
| F6-5 | `m₀`; `c₀ = ⌈R ÷ U⌉`, `q = ⌊R ÷ c₀⌋`, `q₊ = R mod c₀`, the extra units in symmetric pairs plus the centre; all 0 when `R = 0` | Engage | exact search; ceiling, floor | `N < 2³²` |
| F6-6 | the radius test exact (256-bit); `A = M + R d′ ÷ ρ` with the shift `σ` and the floor root `ρ`; `L` by the shift `τ` and a floor root; the obstruction predicate on µm points | Engage | exact; half away; floor; half away to µm | `|A − A*| ≤ 10` s-units; `| |Δ| − L | < 2^τ (1 + √3)`, relative `< 2⁻²⁰` for `L ≥ 2²⁰`; `R d′ < 2¹²⁴`; squares `< 2¹⁵⁰` (256-bit) |
| F6-7 | progress: `⌊(Δᵢ u + remᵢ) ÷ L⌋`, Euclidean remainder | each transit tick | floor (exact at `L`) | `< 2¹²⁷` |
| F6-8 | the transit velocity `Δᵢ u ÷ L`; the exit velocity `v₀ Δᵢ ÷ L` | each transit tick; arrival, drop-out | half away | `< 2¹²⁶` |
| F6-9 | the arrival reframe: positions and orientation by F4 row 9; velocity by `rotate_t` per link, no cross term | arrival | F4 rows 6, 9 | F4's link bounds |
| F6-10 | ticks from µs: `t × 60 ÷ 10⁶`, at least 1 for spool and cooldown | admission | half away | `< 2²⁶` ticks |
| F6-11 | the f32 fields → ppm (`rate`, `min`, `max`); the angle limits → `round(10⁶ cos(θ π ÷ 180))` | admission | half away from the exact f32 value; binary64 `libm::cos` once, then half away | §9 |
| F6-12 | `cos_ppm = clamp(10⁶ (f · w′) ÷ (2³⁰ ⌊√Σw′²⌋), ±10⁶)`, `w′ = w >> σ_w` | stage 3q; Engage | arithmetic shift; floor square root; half away; clamp | `< 2¹¹²` |
| F6-13 | the requirement: `min + (max − min) × clamp(distance ÷ range)` | stage 3q; Engage | binary64 in the written order, half away once | `[min_ppm, max_ppm]` |
| F6-14 | calibration step `rate_ppm cos_ppm ÷ (60 × 10⁶)`; `T_abort` | stage 3q; the leg's end | half away | `< 2⁶⁰`; `< 2¹⁰⁰` |
| F6-15 | publication: `travelled_mm`, `length_mm` (floor), `speed_mm_s` (half away), `calibration_ppm` (floor, capped) | each publication | as stated | |

## 11. Determinism

Everything that enters state is an exact integer. The two `f64` paths are admission-time cosines (F6-11) and the
calibration requirement (F6-13); each is binary64 `+ − × ÷` and `libm::cos` in a written order, rounded once into an
integer, under F4's and F5's contract (no FMA, SSE2 on both targets, pure-Rust `libm`). The plan is a function of
integers; the progress step is integer arithmetic with an exact invariant; the radius test and the obstruction
predicate are exact 256-bit comparisons; the departure and arrival use F4's and F5's link algebra.

**256-bit helpers** (`flight/num.rs`'s `I256`, extended and tested on their own): the product of two `i128`, the sum,
the comparison, the remainder check of §8.2, and **one division**: `mul_div_half_away(a, b, d)`, the 256-bit product
of two non-negative `u128` divided by a positive `u128` and rounded half away, exactly (long division on 64-bit limbs),
for the stage-two speeds (row F6-4; its quotient is below 2⁶³). No 256-bit square root is needed (§6.1 shifts
instead). It runs once per ramp or braking tick of a ship in transit, inside the cost budget (§12).

**Witnesses** (`scripts/check_determinism.ps1`, a `uc-conformance` line each): the plan's `(n₁, n₂, m₀, c₀, q, q₊, N,
peak)` and the arrival position for the legs of §6.4's table on the synthetic profiles; the radius construction's `A`
for an axis, a diagonal, a 1 µm radius and a `σ > 0` case; the cosine limits for the three route drives' angles;
`cos_ppm` at 0°, 5°, 8°, 90°, 180° and one s-unit off-axis at 2⁸⁶; the requirement at `jump_range` = the f32 maximum,
1 m and a distance equal to it; the obstruction predicate at its boundary cases (§12); every corpus case's quantum
event lines.

## 12. Tests and exit checks

### PR 1

- **`uc-pack`:** the quantum section round-trips; refusals: a non-finite f32 field, trailing bytes, an unknown schema;
  a bundle whose ship lacks it is refused under the new requirements (`UC_INCOMPATIBLE`), and an older pack with kind 3
  only is refused (F0's test).
- **Archive test** (`cargo test -p scviewer-core --test quantum_data -- --ignored`): for the Golem, C2 and Gladius,
  every field of both profiles and the top-level leaves equals the record (the f32 bits exactly; F2's converted fields
  equal `Flight::quantum`'s); the inventory checked both ways against `scviewer schema SCItemQuantumDriveParams` and
  `SQuantumDriveParams`; prints the Golem table of §1. Equal section digests on both targets (decode and re-encode).
- **Admission** (`uc-rules`): each bound of §9 at its edge (admitted) and one past it (refused, naming the field):
  `n₁ + n₂` at 2¹⁶ and 2¹⁶ + 1; `min_ppm` 0 refused and 1 admitted; a warning angle of 90° admitted and the next f32
  refused; a destination with `arrival = obstruction` refused; a body destination whose `|marker| + arrival + 1 m`
  reaches one µm beyond its grid refused, at the grid admitted; the same for a moon's destination against both the
  moon's and the planet's grid; two destinations on one body frame admitted.
- **Regression.** Every existing test and corpus case passes with the re-written fixtures; the corpus goldens change
  only by the bundle digests (reviewed as such).
- **Prep.** `c2_hangar`, `golem_showcase` and `phase1_route` re-prepped and deep-checked (`scenario-verify`).

### PR 2

**The state machine.**
- Every row of §4.3, with every field it sets checked (and every field it keeps); every refusal of §4.4, each with its
  receipt (`APPLIED` result 0, `DENIED` with the tagged code, `STALE`) and the unchanged state; orders by a stale
  pilot tuple; `UC_BAD_COMMAND` admissions.
- **Refusal receipts across a checkpoint** (r1 finding 5; r2 finding 6): for each code 1–19, a checkpoint right after
  the refusal restores, and the lane's receipt recovered by `uc_lane_receipt` after a resync equals the published one.
  The validator, which checks the representation only, refuses an untagged non-zero `DENIED` result, a high word other
  than 21, a code of 0 or 20, and a tagged result on a code other than `DENIED`. That only `UC_QUANTUM` writes the
  tag is tested at execution (every other command kind's `DENIED` receipt has result 0).
- Spool: 318 ticks for the Golem; Unspool resets calibration; Spool refused in Cooldown and Transit.
- **Calibration** (a ship turned in place by a scripted angular velocity): progress at 0° and at 5° (300 and 302
  ticks); a stall between 5° and 8° (progress constant); a reset beyond 8° and at 120° (`QT_CALIBRATION_LOST`; never a
  negative increment); the delay (no progress before `target_tick + 90`); no progress inside an obstruction sphere; a
  retarget and ClearTarget reset; `QT_CALIBRATED` on reaching the requirement from below, again after a rise of the
  requirement is made up.
- **Engage's current checks** (finding 6): a calibrated ship that drifts to 6° is refused 18, and departs once back
  within 5° (progress kept); a stage-1 batch "turn command, then Engage" uses the pose the turn left, and the reverse
  order uses the earlier pose; a requirement raised above the progress by flying away (a synthetic 1 m `jump_range`)
  is refused 3.
- The requirement equals `min_ppm` for the f32-maximum range, and for a synthetic 1 m range at 1 m equals `max_ppm`.
- **Target at the end of time** (r2 finding 7): a ship restored at tick `2⁶⁴ − 2` with a target selected at that tick
  and a positive delay steps one tick without overflow; its delay bit is 0; with a delay of 0 it calibrates on that
  tick.
- **Publication** (r2 finding 5): `UcQuantum` in every untargeted state (a new ship, Idle, Spooling and Spooled without
  a target, Transit, Cooldown, after ClearTarget) has `flags` bits 0–4 and `calibration_ppm` 0; a targeted ship that
  turns and moves under the model after its stage 3q is checkpointed, restored and published: the first publication
  equals the uninterrupted run's, field by field.
- Cooldown: 864 ticks after arrival and after a refused arrival; the abort scaling at a known speed; `QT_READY` and
  Idle afterwards, every field 0.

**The route geometry** (finding 1), against a 256-bit rational oracle:
- the radius test at `|d|² = R²` (refused) and `R² + 1` (admitted), on an axis and on a diagonal (`d` = (R, R, 0)
  scaled to the boundary by an exact Pythagorean triple), and with `r = 1 µm`;
- `A` within `ε_A` of `A*` for: an axis (exact), a diagonal, `r = 1 µm` with `|d|` just above `R`, `|d|` at 2⁷³ (the
  shifted case), and 10,000 random cases; `|A − M|` within `ε_A` of `R`;
- the route length (r2 finding 4): `| |Δ| − L | < 2^τ (1 + √3)` on random routes; review r2's short diagonal
  (`M` = 0, `R` = 3,600, `S` = (1,801, 3,119, 0): `A` = (1,800, 3,118, 0), `L` = 1) refused 13, and a diagonal with
  `L` just above 2²⁰ admitted with `| |Δ| ÷ L − 1 | < 2⁻²⁰`;
- the grid-edge arrival: a destination admitted with equality in §9's margin, the carried arrival inside the grid on
  both targets.

**The plan and the leg.**
- **An independent oracle** (a separate implementation in the test support, from §6.4's formulas, in `i128` and
  `I256` without sharing code with `quantum.rs`) gives `n₁, n₂, m₀, c₀, q, q₊, N`, the peak and every tick's
  displacement for the legs of §6.4 and for random profiles within §9's bounds; the rules match it exactly.
- **Against the client's continuous law** (the binary64 reference of §2.2, all three branches): the duration within
  [−2, +3] ticks and the peak within `3 a_max`, for the legs and 3,000 random routes from 1 km to 40 Gm, with the
  extremes reported (§6.4).
- **Exactness:** every full leg ends at `A` exactly; every tick satisfies §6.5's invariant (256-bit check); the
  velocity is within one v-unit of each tick's position change.
- **The ramp** (r2 finding 3): for every profile tested, every acceleration is non-negative and the ramp ends at
  exactly `D_v`; review r2's falling profile (`D` = 83,334, `E` = 0, `A₁` = 600, `A₂` = 1 mm/s²: `n₂` = 16,639, last
  acceleration 1,018, not −122) and 2,000 random rising and falling profiles; `mul_div_half_away` against a big-integer
  oracle at its extremes (a product of 2¹³⁶, ties).
- **Symmetry** (r2 finding 8): the displacement sequence equals its mirror exactly, except, when `c₀` is even and `R`
  odd, at plateau tick `c₀ ÷ 2` and its mirror, by one v-unit; cases with `q₊` = 0, even and odd, and `c₀` even and odd
  (the 10 Gm leg: `c₀` = 2,083, `q₊` = 207, exactly symmetric).
- **`a_max`** (r2 finding 8): defined and used at `m₀ = 0` (`{a(1)}`), mid-ramp, and after the full ramp (`{a(m₀)}`).
- **Plateau and short routes** (finding 2): `R = 0` (`c₀ = q = q₊ = 0`, no division), `c₀ = 1`, `c₀ = 2`; `m₀ = 0` (a
  route shorter than `2 v(1)`); a full ramp with a long plateau; `v₀ = E_v` (`n₁ = 0`).
- **Counters and ticks** (finding 2): a drive at `D` = 1 mm/s on routes giving `N = 2³² − 1` (admitted, planned in
  closed form) and `N = 2³²` (refused 13); `k₀` near `u64::MAX` with `k₀ + N − 1 + T_max` at `2⁶⁴ − 1` (admitted)
  and `2⁶⁴` (refused); the progress product at 2¹²⁶ admitted and 2¹²⁶ + 1 refused (synthetic `Δ` and speed).
- **Abort** (finding 3): in the Engage's own batch (`index = 0`: `QT_ABORTED` and `QT_DROPPED` in stage 1, the ship
  at `S`, `T_abort` from `v₀`); at the first ramp tick, mid-ramp, at `m₀`, on the plateau's first and last tick
  (`q₊` ticks moved and not moved), and with `c₀ = 0`; refused at `index = m₀ + c₀` (16) and outside Transit (15); the
  drop-out position equals the oracle's, no epoch moves, `QT_DROPPED` once, `T_abort`. **Checkpoints at the tick of each
  abort, the tick after, and the last braking tick, restored and stepped, give the same positions, events, cooldown and
  state hashes as the uninterrupted run.**
- **A second Abort** (r2 finding 1): in the same batch as a first Abort at `index = 0` (refused 15, the ship already
  in Cooldown); in the same batch as a first Abort at `index > 0` (refused 19); on a later ramp tick of the cut leg and
  on one of its braking ticks (19); in each case `cut`, the effective plan and the remaining motion are unchanged.
- **The settled tick** (r2 finding 2): after an `index = 0` Abort, the tick's publication has the ship at `S` with the
  exit velocity; the counters show no sample, stage 3q, model step, integration, contact or crossing for it on that
  tick; on the next tick it is stepped as an ordinary ship in Cooldown (F5's crossings included); a checkpoint taken
  after the settled tick restores and replays equally.
- **No per-cell work** (F0's exit; finding 4): counters for environment samples, gravity walks, link walks
  (`World::link`), containment tests, carries and stage-6 crossing evaluations, kept per entity over its whole tick.
  A ship in Transit with no order that tick records zero in each on every transit tick but its last (the arrival's own
  carry and grid checks), and its step's operation count is the same at the first ramp tick, at `D` on a 40 Gm plateau
  and while braking. A session with 0 and with 1,000 ships in transit records the same totals for every other entity.

**Departure and arrival.**
- **Arrival into a spinning body frame:** the synthetic world fixture (`uc-pack/fixtures/world.json`) gains a station
  frame and destination on the planet's line (Green Glade's arrival 24 km and obstruction 8 km; the planet's arrival
  1,050 km and obstruction 1,008.9 km). A Golem-profile ship 1 km out from the station, aligned, at rest:
  - departure from the station frame to the star frame, one membership increment, `QT_DEPARTED`;
  - the plan: `n₁ = 1`, `n₂ = 757`, `m₀ = 578`, `c₀ = 2`, `N = 1,158` (Appendix B's oracle values for
    `L = 1,287,993,655 m`);
  - arrival at `k₀ + 1,157`: the ship in the planet's frame, its position the analytic arrival point rotated by
    `q(k)` within `ε_A` plus the link bound (F5 §2.4), its velocity the exit velocity rotated without the cross term,
    angular zero; **exactly one** membership increment and **exactly one** `QT_ARRIVED` for the leg, and no
    `QT_DROPPED`;
  - F5's crossings did not run for the ship during the leg (the counters) and do not move it after (it is inside the
    grid); the planet's gravity applies from the next tick, and a reference-model Golem holds there.
- **Nested bodies** (finding 10): a moon inside the planet's grid, a destination on the moon, a route from the star
  frame: one arrival crossing into the moon's frame, one membership increment, one `QT_ARRIVED`; F5's rule makes no
  change on the next tick. A destination admitted at equality of the margin against both grids arrives inside both.
- **Refused arrivals** (finding 7), separately:
  - **permanent:** a ship restored with its membership epoch at `u64::MAX` arrives: `QT_DROPPED`, never `QT_ARRIVED`,
    no epoch change, the ship at `A` in `F`; on every later tick F5's entry is refused, unevented, and the ship stays
    in `F`;
  - **clearable:** a transiting ship carrying a chain at the depth limit: `QT_DROPPED`; when a carried ship leaves by a
    command reframe, F5's entry commits on the next tick (one membership increment, no event).
- **Refusals with geometry:** 7 just inside the planet's obstruction sphere and admitted on it; 8 from the hangar
  frame; 9 from a ship frame; 10 at the radius boundary (above); 11 targeting the city from the star frame; 12 with a
  path grazing the planet's obstruction sphere one µm inside, admitted one µm outside, and a start inside a sphere
  skipped; 14 with a departure reframe beyond the admitted range; 18 at 6°.
- **Which tick:** the departure reframe reads `q(k₀ − 1)`, the arrival `q(k)`; checkpoints at `k₀ − 1`, `k₀`,
  `k₀ + 1`, at the ramp's end, on the plateau, at the first braking tick, and at the last tick − 1, restored and
  stepped, give publications, events and state hashes identical to the uninterrupted run.
- **Swapped ids** give the same outcomes; a passenger carried in a transiting ship stays carried.
- **Seam:** the quantum cases replay under the substitute model with the same leg (transit is model-independent: the
  positions and the arrival are identical under both models, byte for byte, from `k₀` to the arrival).
- **Restore** (finding 9): §8.2's malformed-checkpoint set and round trips.

**ABI.** `UC_QUANTUM` round trip and admission refusals; the v3.3 buffers and publication, mixed coverage
`UC_INVALID`, a v3.2 caller still served (its prefix); the `UcQuantum` fields at each phase and its 104-byte layout
in Rust and C; the game builds and its corpus run equals `uc-bot`.

**Corpus** (`uc-conformance/src/scripts.rs`; goldens per model; `check_determinism.ps1` equal on both targets):
- model-independent: `quantum-states` (orders, refusals and their receipts), `quantum-calibration`, `quantum-leg` (the
  fixture's route with the Golem's profile: spooled at 318, calibrated at 390, departure at 391, arrival at 1,548;
  1,600 ticks, restore inside the ramp), `quantum-short`, `quantum-long` (a plateau), `quantum-abort` (every abort
  point of the list above, restores included), `quantum-refusals`, `quantum-dropped`;
- every case prints its quantum events (`quantum <case> <tick> <code> <entity>`) and counts; `quantum-leg` asserts one
  `QT_ARRIVED` and no `QT_DROPPED`.

**The real route** (archive, Windows and Linux; `viewer/verification/WP-F6.md`):
- `uc-bot --quantum-route BUNDLE` on the prepared `phase1_route` bundle: creates the Golem 100 m above Green Glade's
  exterior pad, aligned with Hurston, at rest; Spool and Target at tick 1; Engage when the published flags say
  calibrated and aligned; prints each event, the plan, the arrival tick, the arrival position in Hurston's frame (mm)
  and the state hash.
- Run by `scripts/check_determinism.ps1 -QuantumRoute <bundle>` (`build_linux.ps1` passes it to the Linux `uc-bot`):
  every line equal on both targets. **F0's exit check: the arrival tick and the state hash equal on Windows and Linux,
  equal to the oracle's arrival tick, and exactly one `QT_ARRIVED`.**
- Expected (oracle, to be confirmed by the run): Spooled at tick 318, calibrated at tick 390 (90 delay + 300),
  departure at 391, `N` within one tick of 1,158, cooldown 864 ticks.

**Cost** (§2.4 of the PU design): µs per entity-tick on Windows and Arch, 1,000 ships in transit and 1,000
calibrating, beside F4's and F5's figures, against 3 µs at p99; the Engage pass reported separately (≤ 2¹⁶ steps).

## 13. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| 128 m interest cells (re-registered) | the disposition's "quantum progress along the route with explicit arrival crossings" is implemented: a route identity `(destination, F, S, A)`, progress as a per-tick integer along it, one arrival crossing evented once; the 27-cell neighbourhood stays deferred to Phase 3 | **adopt** (WP-F6) |
| Quantum section | kind 6 schema 1: both profiles and every scalar leaf of `SCItemQuantumDriveParams` (Appendix A); F2's units for F2's fields, raw f32 bits for the rest; required of every ship | storage units WP-F2's; layout **Sourced** (`sub_145641070`); the move from kind 3 **Declared** (amends WP-F0, WP-F1) |
| Quantum states and orders | Idle, Spooling, Spooled, Transit, Cooldown; Spool, Unspool, Target, ClearTarget, Engage, Abort under the pilot fence; refusal codes 1–19; every transition's fields (§4.3); at most one cut per leg; the settled tick after an `index = 0` Abort; after cooldown Idle, unspooled, untargeted; the stage-3q sample stored for publication | state names **Sourced** (`sub_1455cd770`); our machine **Declared** |
| Refusal receipts | `DENIED` `UC_QUANTUM`: `result = (21 << 32) \| code`, code 1–19, self-describing; the checkpoint validator accepts exactly that representation besides an applied create's id, and does not (cannot) check the command kind | **Declared** (amends WP-F1's receipt contract) |
| Travel law | five segments: `A₁` to `E`, a linear acceleration ramp `A₁ → A₂` to `D`, cruise, the two mirrored; short routes accelerate to half the distance | **Sourced** (`sub_144dd3dd0`, `sub_144dd5950`, `sub_144db5110`, `sub_144db4f80`, `sub_144d8fb80`); the last segment's sign inferred |
| The plan on ticks | §6.4: `n₁`, `n₂`; stage-two speeds rounded cumulatively (non-negative accelerations, exact `D_v`); the half `m₀`; the plateau `c₀ = ⌈R ÷ U⌉` (all zero when `R = 0`), never above `U`, its remainder in symmetric pairs plus the centre; peak over every emitted tick; `a_max` over the ramp accelerations next to the half that exist; `n₁ + n₂ ≤ 2¹⁶`, `N < 2³²`, `k₀ + N − 1 + T_max < 2⁶⁴`; within [−2, +3] ticks and `3 a_max` of the client's law | **Declared** (the lattice's form of the sourced law) |
| Route geometry | the radius test exact in s-units; `A` by the shifted construction within 10 s-units; `L` by the shifted root, within `2^τ (1 + √3)` absolutely; routes with `L < 2²⁰` s-units refused, so `L` is within one ppm; progress `pos = S + ⌊Δ travelled ÷ L⌋` with an exact remainder; transit velocity `round(Δ u ÷ L)` | **Declared** |
| Arrival point | on the line from the marker to the ship at the arrival radius; no lateral offset | line **Sourced** (`sub_1455a1b50`); radius field inferred; offset 0 **Declared** (client cvars `v_qdrive.maxArrivalDelta`, `…DistanceForDelta`, random) |
| Route frame and fixed marker | the lowest common ancestor; the marker fixed in it (refusal 11) | **Declared** |
| Start and exit speed | `v₀` the forward speed clamped to `[0, E]`; exit velocity `v₀` along the route; arrival velocity rotated without `Ω × r`; angular 0; orientation held | `v₀`'s source **Sourced** (`sub_14562c220`), its reading **Declared**; the rest **Declared** |
| Transit | no environment sample (queries answer the vacuum), gravity, aerodynamics, contact or F5 crossings; no model step; actuation zero | **Declared** |
| Arrival | one frame change from `F` to the destination's frame, however many body grids; each body grid on the path checked on the carried position; success: one membership increment and one `QT_ARRIVED`; failure (refused reframe, a failed grid check, an exhausted epoch): `QT_DROPPED`, no epoch change, F5's unevented rule afterwards | **Declared** |
| Arrival grid margin | every body ancestor `B` of a destination: `|marker in B| + arrival radius + 1 m ≤ r_B` | **Sourced** design rule (`sub_1455e3c30`) with F5's band **Declared** |
| Spool | `round(60 spoolUpTime)` ticks, linear | field **Sourced**; law **Declared** |
| Calibration | requirement `min + (max − min) clamp(distance ÷ jumpRange)`; progress `cos θ × rate × dt` within the process angle, stall to the warning angle, reset beyond; no latch: Engage checks the current requirement and alignment; power ratio 1; the delay after targeting; not in an obstruction sphere; not in cooldown; admitted `min ≥ 1`, angles `≤ 90°` | law **Sourced** (`sub_14567c030`); `jumpRange` as the range inferred; the Engage recheck, power, delay, cooldown and admission **Declared** |
| Cooldown | `round(60 cooldownTime)` ticks after a leg; after a cut, scaled by the abort tick's speed ÷ drive speed | **Sourced** (`sub_145651dc0`) |
| Restrictions | within the obstruction sphere about the nearest body ancestor's origin (largest radius among its destinations); `Interior` frames; ship frames; within the arrival radius; fuel, power, towing, interdiction and jump points not modelled | flags **Sourced** (`sub_1455fbf10`, `sub_1455deec0`, `class_148aaf098__vf239`, `__vf240`), the origin **Sourced**; the geometry **Declared** |
| Path obstruction | the segment `[S, A]` against every destination's obstruction sphere (body origin or marker), spheres containing `S` skipped, exact on µm points | **Declared** (the client raycasts quantum obstacle entities) |
| Abort | accepted before braking and only once (a second Abort refused, 19); the cut recorded against the original plan; braking mirrors from the cut; at `index = 0` an immediate drop-out and a settled tick; drop-out in the route frame | **Declared** (the client's emergency state not traced) |
| Admission and engage bounds | §9 | **Declared** |
| Events | `QT_*` codes 64–71, after the tick's command events | **Declared** |
| ABI v3.3, encoding 4, checkpoint v6 | `UC_QUANTUM` 21, `UcQuantum` 104 bytes, `UC_CAP_QUANTUM`; the ship row's quantum state (56 + 236 bytes); `RULES_VERSION` 4 | **Declared** |
| Rounding | rows F6-1 to F6-15 | **Declared** |
| Drive multipliers | `driveSpeed`'s multiplier 1 (full power, no crafting modifiers) | **Declared** (the client multiplies by a drive field, `sub_144d8fb80`) |

## 14. What stays Declared

| Item | § | Trigger | Consequence | Test |
|---|---|---|---|---|
| Kind 6 now, kind 3's quantum carried unread | 3 | always | two copies of F2's fields until a flight schema drops them | the archive test keeps them equal |
| Spool linear | 5.1 | a client spool curve | spool time exact, its shape may differ | 318 ticks |
| Calibration delay after targeting | 5.2 | the client applies the delay elsewhere | calibration starts 1.5 s later or earlier than the client's | delay test |
| Power ratio 1 | 5.2 | a ship below full power | calibration faster than the client's would be | — |
| No calibration in cooldown | 5.2 | a pilot calibrating during cooldown | the client may be ready sooner after a leg | cooldown test |
| No latched calibration; Engage rechecks the current requirement and angle | 5.2, 7.1 | a ship drifting into the warning band, or flying away after calibrating | progress is kept (the client's stall) but Engage is refused (3, 18) until the ship is aligned and the requirement is met again; the client's own Aligning state may let it depart, where we refuse | Engage's current checks |
| Admission `min ≥ 1`, angles `≤ 90°` | 9 | a drive with a zero requirement or a process angle above 90° | refused at session creation | admission edges |
| After cooldown: Idle, unspooled, untargeted | 4.3 | consecutive jumps | the pilot spools and targets again | field checks |
| Tick-lattice plan | 6.4 | always | duration within [−2, +3] ticks, peak within `3 a_max` of the client's (measured [−1.00, +2.14] and 1.88) | the client-law comparison |
| Plateau never above `U`; its remainder symmetric | 6.4 | `R` just above `U`; `c₀` even with `R` odd | one or two ticks below the peak mid-route (the fixture: two at 0.67 `U`), and on short routes the plateau can be the peak; the sequence is symmetric except one v-unit at the plateau's centre when `c₀` is even and `R` odd | plateau and symmetry cases |
| Shifted radius construction | 6.1 | always | `A` within 10 s-units (2.8 nm) of the exact radial point | the geometry oracle |
| Transit velocity `round(Δ u ÷ L)` | 6.5 | always | the published velocity differs from the tick's position change by at most one v-unit per axis | exactness tests |
| Shortest route `L ≥ 2²⁰` s-units | 6.1 | a jump to a point closer than 291 µm beyond the arrival radius | refused (13); the ship flies it | short-diagonal test |
| Cumulative stage-two rounding | 6.4 | always | each acceleration within one v-unit of the exact mean over its tick; never negative, the end exact | ramp tests |
| Stored stage-3q sample | 4.1, 5.2 | a ship moved or turned after its stage 3q | the publication shows the sample, not the end-of-tick pose; restore reproduces it | publication tests |
| Lateral arrival offset 0 | 6.1 | several ships to one destination | they arrive on one line; the client spreads them | — |
| Route frame, fixed marker | 6.1 | a destination below a spinning link from the route frame | refused (11) until PR 3 | refusal 11 |
| Obstruction spheres for the client's obstacle raycast; µm predicate | 6.2 | obstacles not in the world section; a start inside a sphere; a path within 2 µm of a sphere | a path the client would refuse may pass, or the reverse; a start inside a sphere is never refused by it; boundary within 2 µm decided on the rounded points | refusal 12 cases |
| Obstruction centre at a body's origin, largest radius | 4.4, 6.2 | a body with several destination records, or a marker off its origin | the most restrictive radius applies; a marker off the origin does not move the sphere | admission of two destinations |
| `v₀`'s reading and clamp | 6.3 | a ship departing backwards or faster than `E` | it departs from rest, or at `E` | `v₀` cases |
| No rotation in transit, no auto-alignment | 7.1 | the client aligns the ship before departure | the ship keeps the attitude Engage accepted (within the process angle) | — |
| Exit velocity without `Ω × r` | 7.2 | arrival into a spinning frame | the ship arrives at `v₀` relative to the body; the inertial carry would add 739 m/s at Hurston's arrival radius | arrival test |
| One crossing for nested grids | 7.2 | a destination below several body frames | one membership increment and event, not one per level | nested-body test |
| Refused arrival → drop-out | 7.2 | a depth limit, an exhausted epoch, a failed grid check | the ship stays in the route frame at `A`; F5's unevented rule takes over (forever refused for an exhausted epoch) | the two refused-arrival tests |
| No environment in transit | 7.3 | a caller asking for a transiting ship's sample | the vacuum is returned | query test |
| Transit ignores gravity, air and contact | 7.3 | always | as the client's kinematic envelope | counters |
| Abort by mirrored braking, once; immediate drop-out and a settled tick at index 0 | 6.6 | an abort in transit | the drop-out point is the mirror's; the client's emergency motion may stop elsewhere; a pilot cannot shorten an abort further; an Abort in the Engage's own tick leaves the ship unmoved for that tick | abort, second-abort and settled-tick cases |
| Restriction geometry (codes 7–9) | 4.4 | a ship near a body, in a hangar, carried | refused as the client's flags say, by our frame tests | refusal cases |
| Arrival radius as the arrival distance | 2.3 | the client reads another field | arrival points move by the difference | — |
| `jumpRange` as the calibration range | 2.4 | the client reads another field | the requirement may differ for drives with a finite range (none on the route) | requirement cases |
| Tagged refusal receipts, validated by representation | 8.1 | a caller reading `result`; a forged checkpoint | a `DENIED` quantum receipt's result is non-zero; a checkpoint could carry a tagged result on another lane's receipt and restore would accept it (the executor never writes one) | receipt and checkpoint tests |
| Bounds and rounding | 9, 10 | content or routes beyond them | refused at creation or at Engage | edge tests |

## 15. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `WP-F0-phase1-plan.md` "Flight-model seam" → "Pack data" | the quantum drive moves to kind 6 now; kind 3's `quantum` stays carried and unread; the ship requirement `(quantum, 1)` is the ruleset's, not the model's |
| 1 | `WP-F1-entity-registry.md` §"Content" | F6 adds the pair `(quantum, 1)` (was "F6 therefore adds no pair") |
| 1 | `WP-F2-flight-data.md` §2 "Quantum" | the rules read kind 6; F2's fields are mirrored there and checked equal |
| 1 | `docs/pu/simulation-pack.md` | kind 6, schema 1, its fields and writer |
| 1 | `docs/04-persistent-universe.md` §4 | the quantum-section row |
| 2 | `WP-F0-phase1-plan.md` row F6 | the exit check names the route bundle's witness (`uc-bot --quantum-route` on both targets), the oracle's arrival tick and the single `QT_ARRIVED`. This text does not depend on owner question 1; its answer amends F0's trip (PR 3 or F7) separately |
| 2 | `WP-F1-entity-registry.md` (receipts) and `ucsim::checkpoint` | a `DENIED` `UC_QUANTUM` receipt's tagged `result`, and its checkpoint validation (§8.1) |
| 2 | `WP-F5-gravity-atmosphere.md` §2.5, §3.1 | stage 2 and stage 6 skip ships in Transit; the arrival or drop-out replaces F5's step on the leg's last tick; `World::environment` answers the vacuum for them |
| 2 | `WP-F3-world-pack.md` §5.4 | the arrival geometry, declared by F6 (§6.1, §7.2) |
| 2 | `docs/04-persistent-universe.md` §3 (ABI v3.3, encoding 4, checkpoint v6) and §4 | PR 2's rows of §13 |

## 16. Owner questions

1. **How the trip reaches Lorville from Hurston's arrival point.** The client reaches a surface destination by a
   spline jump from inside the body's zone (§2.4). Hurston's arrival point lies on the line from Green Glade, close to
   Hurston's equatorial plane; Lorville is at about 34.9° latitude, so even at the best spin phase the arrival point is
   about 620 km from Lorville, and up to about 2,600 km around the planet otherwise.
   - **(a)** PR 3: the client's spline jump (`splineJumpParams`, 500 km/s) from the arrival point to Lorville's
     destination (arrival radius 20 km), in Hurston's frame. *Recommended*: it is the client's own path, and F7's
     descent then starts 20 km from Lorville.
   - **(b)** No PR 3: F7 flies from the arrival point, and F11 picks the departure tick for the best phase: at least
     about 10 minutes at the Golem's 1,010 m/s `maxSpeed`, longer in SCM.

   Neither choice blocks PR 1 or PR 2.

No other owner decision is needed: the declared items in §14 are choices the data cannot make, and none changes F7's
or F11's acceptance on the route.

## 17. Out of scope

- Quantum fuel and its conversion (decision 6), power, heat, the resource network's states.
- Group (party) travel and `disconnectRange`, interdiction, jump points, towing.
- The client's random arrival spread; quantum boost (the `_NEW` drive).
- Presentation: the HUD, the travel effects and the `VFX*`/`ShaderNode*` velocities (carried for F9), camera effects.
- The surface leg, unless the owner chooses (a) (PR 3, §18).
- Interest management and witnessing of ships in transit (Phase 2/3: the route identity is what they will subscribe
  to).

## 18. PR 3 — the surface leg (scope fixed now, design reviewed before it starts)

Only if the owner chooses (a). In scope:
- a destination whose frame is a descendant of a body frame (Lorville's city), engaged from inside that body's frame
  (the ship within the body's grid; the client's zone rule, `sub_1455e3c30`); the route frame is the body frame,
  where the marker is fixed (refusal 11 no longer applies to it);
- the path of `CTravelEnvelope::PopulateSpline` (`sub_144dc7280`) around the body's obstruction sphere, with the
  obstruction radius and arrival distance of `sub_1456259e0`, and the `spline` profile; progress along that path by
  §6.4's plan on its length;
- the arrival point and frame for a surface destination (the Lorville city frame), the exit velocity's direction
  along the path's end;
- tests: the Hurston arrival point → Lorville leg reproducible to the tick on both targets, one arrival crossing.

Its design (the path's geometry in integers, its admission, its rounding rows) is written against what PR 2 built and
reviewed before implementation.

## Appendix A — the quantum section's inventory

`SCItemQuantumDriveParams` (the drive component; layout `StarCitizen.exe 4.10.201.48085 sub_145641070` for
`SQuantumDriveParams`, 29 members). The archive test checks this list against the record schema both ways.

| Leaf | Class | Field in kind 6 |
|---|---|---|
| `params`, `splineJumpParams` | profiles | `normal`, `spline` |
| `jumpRange` | Used (calibration range) | `jump_range` (bits) |
| `disconnectRange` | Carried (group travel, §17) | `disconnect_range_mm` |
| `quantumFuelRequirement` | Carried (decision 6) | `quantum_fuel_requirement` (bits) |
| `heatParams.{inFlight, postRampDown, preRampUp, rampDown, rampUp}ThermalEnergyDraw` | Carried | `heat` (bits, this order) |
| `tracePoint` | Excluded: a string, empty on the route drives | — |

`SQuantumDriveParams` (each profile):

| Leaf | Class | Field |
|---|---|---|
| `driveSpeed`, `engageSpeed`, `stageOneAccelRate`, `stageTwoAccelRate` | Used | F2's conversions |
| `spoolUpTime`, `cooldownTime`, `calibrationDelayInSeconds` | Used | F2's conversions |
| `calibrationRate`, `minCalibrationRequirement`, `maxCalibrationRequirement` | Used | bits |
| `calibrationProcessAngleLimit`, `calibrationWarningAngleLimit` | Used | bits |
| `interdictionEffectTime` | Carried (§17) | bits |
| `VFXSpoolEndVelocity`, `VFXPinchEffectTime`, `VFXPinchMaxVelocity`, `VFXEntryFlashVelocity`, `VFXTrailStartVelocity`, `VFXTravelEffectStartVelocity`, `VFXTravelEffectEndVelocity`, `VFXExitEffectVelocity`, `ShaderNodeEngageVelocity`, `ShaderNodeShutdownVelocity`, `ShaderNodeMaxStrengthVelocity` | Carried (F9) | `effects`, bits, this order (the record's) |
| `idleState`, `travellingState` | Excluded: resource-network states (power, fuel, coolant; decision 6, no power model) | — |
| `beginQuantumTravelInteraction`, `abortQuantumTravelInteraction` | Excluded: interaction records, null on the route drives | — |
| `effectTags` | Excluded: a presentation tag record (F9 reads it from the archive if needed) | — |

The tank: `ResourceContainer.capacity.standardCargoUnits` (Carried, decision 6), F2's `tank_capacity_uscu`.

## Appendix B — the plan's worked values

Computed for revision r3 by a third independent exact (BigInt) implementation of §6.4 as revised (cumulative
stage-two speeds, the symmetric plateau): it emits every displacement and checks the non-negative accelerations, the
exact `D_v` at the ramp's end, the sum, the symmetry with its one allowed exception, the plateau cap and the peak over
all displacements; a binary64 integration of §2.2's three branches gives the client's figures. The PR's oracle
recomputes them again. `L` from Green Glade's pivot to Hurston's arrival point is 1,289,044.655 − 1,050 =
1,287,994.655 km; the fixture's leg (1 km out from the station, on an axis, so `A` and `L` are exact) is
1,287,993.655 km. Speeds in v-units (1/60 µm/s).

| Leg | `n₁` | `n₂` | `m₀` | `c₀` | `q` | `q₊` | `N` | `v(m₀)` | Peak (emitted) |
|---|---|---|---|---|---|---|---|---|---|
| Golem, pivot | 1 | 757 | 578 | 2 | 5,088,177,596,462,965 | 0 | 1,158 | 9,047,158,375,559,873 | `v(m₀)` (150,785,973 m/s) |
| Golem, fixture | 1 | 757 | 578 | 2 | 5,086,377,596,462,965 | 0 | 1,158 | 9,047,158,375,559,873 | `v(m₀)` (150,785,973 m/s) |
| Gladius, pivot | 1 | 616 | 588 | 1 | 5,558,677,178,194,928 | 0 | 1,177 | 9,053,873,160,401,930 | `v(m₀)` (150,897,886 m/s) |
| C2, pivot | 2,677 | 4,243 | 1,042 | 2 | 3,901,151,250,000,000 | 0 | 2,086 | 4,438,138,500,000,000 | `v(m₀)` (73,968,975 m/s) |
| Golem, 10 Gm | 1 | 757 | 758 | 2,083 | 13,150,138,921,844,733 | 207 | 3,599 | 13,152,000,000,000,000 (`D_v`) | `v(m₀)` (219,200,000 m/s) |
| Golem, 30 km | 1 | 757 | 3 | 2 | 22,937,305,663,005 | 0 | 8 | 20,624,737,819,649 | **`q`** (22,937,305,663,005: 382,288 m/s) |
| Review r2's falling profile (`D` 83,334, `E` 0, `A₁` 600, `A₂` 1), 500 km | 0 | 16,639 | 16,639 | 337,830 | 5,000,028,806 | 267,524 | 371,108 | 5,000,040,000 (`D_v`) | `v(m₀)` (83.334 m/s) |

Golem, accelerations (v-units per tick): `a(1)` = 90,000,000,000 (stage one's single tick, 0 → 1,500 m/s); the first
stage-two acceleration 10,257,956,517,346; the last 24,489,493,945,005. The falling profile's first is 599,984 and its
last 1,018 (round 1's per-tick rounding gave −122).

The 10 Gm leg's plateau (`c₀` odd, `q₊` odd) and every other leg in the table are exactly symmetric.

Against the client's law (§6.4): over 3,000 routes from 1 km to 40 Gm with the three drives, duration − client
∈ [−1.00, +2.14] ticks, |peak − client peak| ≤ 1.88 `a_max`; 2,000 random admitted profiles, rising and falling,
satisfy every invariant.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f6-brief-terra1.md`) | 12 (6 P1, 5 P2, 1 P3) | Revised (r2). **1** the radius test exact in s-units (256-bit), `A` by a shifted construction with a derived bound `ε_A` ≤ 10 s-units, `L` by a shifted root, diagonal, 1 µm and boundary tests (§6.1). **2** `R = 0` defined (`c₀ = q = q₊ = 0`); `N < 2³²` and `k₀ + N − 1 + T_max < 2⁶⁴` refused at Engage before narrowing; slowest-drive and tick-overflow tests (§6.4, §9). **3** the cut recorded against the kept original plan, the effective plan and `u_abort` derived, an immediate drop-out at `index = 0`, aborts only before braking (so a cut never reaches `A`), restore at each abort boundary (§6.6, §8.2). **4** stage 2 skipped for ships in Transit, queries answer the vacuum, the counters cover the whole ship tick (§6.5, §7.3, §12). **5** tagged refusal results `(21 << 32) \| code` and the checkpoint validator amended with them, restore and lane-recovery tests (§8.1). **6** no latched calibration: Engage rechecks the current requirement (3) and angle (new code 18) at stage 1; admission `min ≥ 1` and angles `≤ 90°`; every `cos` band defined (§4.4, §5.2, §9). **7** separate success (`QT_ARRIVED`, one increment) and failure (`QT_DROPPED`, none) contracts; F5's later crossings unevented; permanent (exhausted epoch) and clearable (depth limit) cases tested separately (§7.2). **8** peak over every emitted displacement; Appendix B and §6.4 corrected (the 30 km leg peaks on its plateau) and recomputed by an independent implementation; the bounds measured over 3,000 routes and gated with margin (§6.4). **9** every transition's set fields (§4.3); restore validates identity, geometry, plan, cut, timing and progress, with malformed-field tests; the transit velocity made recomputable (§6.5, §8.2). **10** the arrival's grid membership checked on the carried position for every body on the path, admission with F5's 1 m band against every body ancestor, nested arrivals as one crossing, equality and moon cases (§7.2, §9). **11** the obstruction sphere centred on the body's origin (as the client), several destinations per frame admitted (largest radius), the calibration latch removed; §13 and §14 give every declared rule a row, a consequence and its test. **12** `UcQuantum` is 104 bytes everywhere; the PR 2 amendment to F0 no longer depends on owner question 1 (§15) |
| 2 | Terra (`out/review/f6-brief-terra2.md`) | 8 (1 P1, 7 P2) | Revised (r3). **1** Abort needs `cut = 0`; a second Abort is refused (new code 19, or 15 once an `index = 0` Abort has dropped out), so a cut is never replaced; tests in one batch and on later ramp and braking ticks (§4.3, §4.4, §6.6). **2** an `index = 0` Abort settles the ship for the rest of the tick: stages 2–6 skip it, it is published at `S`, ordinary from the next tick; the mark never survives a tick (§6.6, §7.3). **3** stage-two speeds rounded cumulatively (`E_v + K G(j) ÷ H`, accelerations their differences): the end is exactly `D_v` and every acceleration non-negative for rising and falling profiles, proved (`G` increasing, rounding monotone) and rechecked by a third independent script on review r2's profile (last acceleration +1,018, not −122) and 2,000 random profiles; one exact 256-bit `mul_div` added (§6.4, §11). **4** the route length's absolute bound `2^τ (1 + √3)` and its relative bound stated separately; routes with `L < 2²⁰` s-units refused, so `L` is within one ppm; review r2's short diagonal refused (§6.1, §9). **5** the stage-3q sample (requirement, cosine, delay and obstruction bits) stored in the quantum state and published from it; zero without a target; restore range-checks it; publication after restore and in every untargeted state tested (§4.1, §5.2, §8.1, §8.2). **6** the checkpoint contract narrowed to the self-describing representation, which is all a saved receipt can show; the command kind is the executor's property, tested at execution (§8.1, §12). **7** the delay compares `k − target_tick` (a difference); every tick and counter sum is listed with why it cannot overflow (§5.2, §9). **8** the plateau remainder placed in symmetric pairs plus the centre: exactly symmetric except one v-unit at the centre when `c₀` is even and `R` odd (no symmetric split exists then), and the test asserts exactly that; `a_max` defined over the ramp accelerations next to the half that exist (§6.4). **Sweep:** unchecked tick sums (the table in §9); state from unsaved samples (the stored sample; the settled mark tick-local; every displacement from the tick's number, no running speed kept); rules assuming empty fields (§4.3's list); residuals left to one tick (§6.4's list). Appendix B recomputed |
