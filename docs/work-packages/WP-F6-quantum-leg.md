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
| `calibration` | progress, ppm of a calibration unit (§5.2) |
| `calibrated` | 0 or 1: the requirement was reached since the last reset |
| `cooldown_end` | the tick Cooldown ends (Cooldown only) |
| `leg` | Transit only: the route and its plan (§6) |

A created ship starts Idle with no target. A destroyed ship's state goes with it.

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
log order (F1): a refused order is terminal `DENIED` with its **refusal code** in the receipt's `result` (§4.4); an
applied one is `APPLIED`.

### 4.3 Transitions

| From | Order or condition | To | Effect |
|---|---|---|---|
| Idle | Spool | Spooling | `spool = 0` |
| Spooling | tick with `spool + 1 = spool_ticks` | Spooled | event `QT_SPOOLED` |
| Spooling, Spooled | Unspool | Idle | calibration reset |
| Idle, Spooling, Spooled | Target `d` | same | `target = d + 1`, `target_tick = k`, calibration reset |
| Idle, Spooling, Spooled | ClearTarget | same | `target = 0`, calibration reset |
| Spooled, `calibrated = 1` | Engage, every check of §4.4 passing | Transit | departure (§7.1), event `QT_DEPARTED`; `spool = 0`, `target = 0`, calibration reset |
| Transit (accelerating or plateau) | Abort | Transit (braking) | the plan cut (§6.6), event `QT_ABORTED` |
| Transit | last tick of a full leg | Cooldown | arrival (§7.2), event `QT_ARRIVED` |
| Transit | last tick of an aborted leg | Cooldown | drop-out in the route frame (§6.6), event `QT_DROPPED` |
| Cooldown | tick `k = cooldown_end` | Idle | `cooldown_end = 0`, event `QT_READY` |

- "Calibration reset" sets `calibration = 0` and `calibrated = 0` (event `QT_CALIBRATION_LOST` only when progress was
  non-zero).
- Everything not in the table is refused with its code (§4.4); a refused order changes nothing.
- **After cooldown the drive is Idle, unspooled, without a target (Declared).** The client's spool flags were not
  traced past cooldown; a ship must spool again.
- **The pilot.** Orders need the pilot; the drive's progress and a leg do not. A pilot change, a lease loss or an
  unpiloted ship leaves the state as it is: spooling and calibration continue, a leg completes.

### 4.4 Refusal codes

| Code | Name | When |
|---|---|---|
| 1 | `NOT_SPOOLED` | Engage outside Spooled |
| 2 | `NO_TARGET` | Engage without a target |
| 3 | `NOT_CALIBRATED` | Engage with `calibrated = 0` |
| 4 | `IN_COOLDOWN` | any order but Abort during Cooldown (the client's `TriedSpoolingInCooldown` for Spool) |
| 5 | `IN_TRANSIT` | any order but Abort during Transit |
| 6 | `UNKNOWN_DESTINATION` | Target with an ordinal beyond the world's destinations, or in a session without a world section |
| 7 | `WITHIN_OBSTRUCTION` | the ship lies strictly inside the obstruction sphere of its nearest body ancestor (below; the client's "within atmosphere", §2.4) |
| 8 | `ENCLOSED` | the ship's frame or any of its ancestors is an `Interior` frame (the client's "within an enclosed structure") |
| 9 | `DOCKED` | the ship's frame is a ship frame: it is carried by another ship (the client's "docked") |
| 10 | `AT_DESTINATION` | the ship lies within the destination's arrival radius of its marker (§6.1) |
| 11 | `MOVING_DESTINATION` | the marker is not fixed in the route frame (§6.1); PR 3 lifts it for surface destinations |
| 12 | `OBSTRUCTED` | the straight path passes within an obstruction sphere (§6.2) |
| 13 | `ROUTE_BOUNDS` | a route quantity leaves §9's engage-time bounds |
| 14 | `REFRAME` | the departure reframe is refused (any denial F4's reframe can give: the admitted range, the link check, the angular rate, the depth limit, an exhausted epoch) |
| 15 | `NOT_IN_TRANSIT` | Abort outside Transit |
| 16 | `BRAKING` | Abort while the leg is already braking |
| 17 | `WRONG_SPOOL_STATE` | Spool outside Idle; Unspool outside Spooling and Spooled |

**Checks per action, in this order; the first that fails is the receipt's code:**
- Spool, Unspool: 5, 4, 17. Target: 5, 4, 6. ClearTarget: 5, 4.
- Engage: 5, 4, 1, 2, 3, 9, 8, 7, 11, 14, 10, 13, 12 (14 computes the departure reframe without committing it; 10, 13
  and 12 use its result, §7.1).
- Abort: 15, 16.

**The plumbing these tests need.**
- `ContentFrame` gains `kind: Option<uc_pack::world::FrameKind>` from the world section (`None` for environment-only
  bundles): refusal 8 tests `Interior`.
- `Content` gains `destinations()`: per destination, its content frame, its marker in s-units, its radii in µm and its
  record GUID, admitted at session creation (§9; at most one destination per frame).
- **The nearest body ancestor's obstruction sphere** (refusal 7, and §5.2's calibration condition): the ship's nearest
  ancestor that is a body frame, and the destination whose frame is that body frame. The ship's position is carried up
  to the body frame (positions only, the stage-1 snapshot) and tested against the open sphere of the obstruction
  radius about the marker with F3's containment arithmetic (per axis first, then squares). No body ancestor, no
  destination on it, or a radius of 0: the test passes.
- **Sourced flags we do not model** (out of scope, §17): fuel, power, towing, interdiction, jump points.
- Codes 7–9 follow the client's flags; their geometry is Declared (§14).

## 5. Spool, calibration, cooldown

All counted at **stage 3q**, a new step that runs for every ship after stage 2 and before the model step (§7.3), from
the stage-1 snapshot.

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
  binary64 with `libm::cos`, in that operation order. Golem: `rate_ppm` 1,000,000,000; `min_ppm` 5,000,000,000;
  `c_process` 996,195; `c_warning` 990,268.
- **Delay (Declared):** progress starts `delay_ticks = round_half_away(calibration_delay_us × 60 ÷ 10⁶)` ticks after
  the target was selected: in tick `k` only when `k ≥ target_tick + delay_ticks`. The field's name says "delay"; where
  the client applies it was not traced. Golem: 90 ticks.
- **When it runs** (Sourced conditions, §2.4): state Spooling or Spooled, a target, the delay elapsed, and the ship not
  strictly inside its nearest body ancestor's obstruction radius (refusal 7's test). In Cooldown it does not run
  (**Declared**: the client allows it there, but our cooldown has no spool, which the client also requires).
- **The angle.** `M_p` is the target's marker carried into the ship's parent frame (positions only, the stage-1
  snapshot, `q(k − 1)` for spinning links, F5 §2.4). `w = M_p − p` in s-units. `w′ = w >> σ`, `σ = max(0,
  bitlen(max |wᵢ|) − 60)` (arithmetic shift). `f` is the first column of the ship's quantised matrix (row 5): body +X,
  the forward axis, in the parent frame. Then `cos_ppm = round_half_away(10⁶ (f · w′) ÷ (2³⁰ ⌊√(Σ w′ᵢ²)⌋))`
  (row F6-12), and 0 when `w′ = 0`. Since the arrival point lies on the segment from the ship to the marker (§6.1), the
  direction to the marker is the direction to the arrival point.
- **The requirement** each tick (row F6-13, binary64): `distance_m = (⌊√(Σ w′ᵢ²)⌋ · 2^σ) ÷ 3.6 × 10⁹`; `ratio =
  min(max(distance_m ÷ jump_range, 0), 1)` with `jump_range` the f32 widened; `requirement = min_ppm +
  round_half_away((max_ppm − min_ppm) × ratio)`. For the route drives (`jumpRange` the f32 maximum) it is `min_ppm`.
- **Progress** in tick `k`:
  - `cos_ppm ≥ c_process`: `calibration = min(calibration + round_half_away(rate_ppm × cos_ppm ÷ (60 × 10⁶)),
    requirement)` (Sourced law: cos θ × rate × dt; the power ratio is **Declared** 1, full power);
  - `c_warning ≤ cos_ppm < c_process`: unchanged (stalled);
  - `cos_ppm < c_warning`: reset.
  - When `calibration ≥ requirement` and `calibrated = 0`: `calibrated = 1`, event `QT_CALIBRATED`. A later rise of the
    requirement (the ship flying away) does not clear `calibrated`; only a reset does.
- Golem, aligned exactly: 16,666,667 per tick, 300 ticks (5 s); at 5° off-axis 16,603,250 per tick, 302 ticks.

### 5.3 Cooldown

- After a full leg: `cooldown_end = k_arrival + max(1, round_half_away(cooldown_us × 60 ÷ 10⁶))` (row F6-10). Golem:
  864 ticks.
- After an aborted leg: the client's abort scaling (§2.4) with the speed at the abort order:
  `round_half_away(cooldown_us × 60 × u_abort ÷ (10⁶ × D_v))` ticks, at least 1, counted from the drop-out tick
  (row F6-14). `u_abort` is the per-tick displacement of the last tick before the order (§6), `D_v` the drive speed in
  v-units.

## 6. The leg

### 6.1 The route

A **route** is fixed at the Engage order, at stage 1 of tick `k₀`, from the stage-1 state (spinning links at
`q(k₀ − 1)`):
- **The route frame** `F` is the lowest common ancestor of the ship's frame and the destination's frame (F4's
  `carry` finds the same ancestor). Green Glade → Hurston: the star frame.
- **The marker** `M` is the destination's `marker_um` carried up into `F` (positions only).
- **Fixed in the route frame (refusal 11).** Consider the frames on the path from `F` (exclusive) down to the
  destination's frame (inclusive). `M` is fixed in `F` when none of them spins, or when exactly one spins and it is
  the destination's frame itself with `marker_um = 0` (a spinning frame's origin does not move in its parent).
  Otherwise `M` moves in `F` during the leg and the Engage is refused. Hurston's marker is Hurston's origin, so the
  route qualifies; Lorville's marker below a spinning Hurston, seen from the star frame, does not (PR 3).
- **The start** `S` is the ship's position carried into `F` (the departure reframe's result, §7.1).
- **The arrival point** `A` (Sourced line, Declared lateral offset 0): in µm, `d = round_half_away((S − M) ÷ 3,600)`
  per axis; `ρ = ⌊√(Σ dᵢ²)⌋`; refusal 10 when `Σ dᵢ² ≤ r²` (`r` the arrival radius, µm, exactly); otherwise
  `Aᵢ = Mᵢ + round_half_away(3,600 dᵢ r ÷ ρ)` in s-units (row F6-6). `A` lies on the segment from `M` to `S`, within
  one s-unit per axis of the exact point.
- **The route vector** `Δ = A − S` (s-units, exact) and **the route length** `L = 3,600 ⌊√(Σ eᵢ²)⌋` with
  `e = round_half_away(Δ ÷ 3,600)` (µm, row F6-6); `L > 0` else refusal 13. `L` is the route's length rounded once to
  the µm, in s-units; it is the denominator of progress, not a claim that `|Δ| = L` exactly.
- **Identity.** A route is `(destination ordinal, F, S, A)`; with the drive's profile and `v₀` it determines the plan.
  Nothing about the space between `S` and `A` enters the rules: no cells, no membership along the way.

### 6.2 The path obstruction test (Declared)

The client refuses obstructed paths by a raycast against quantum obstacle entities, which the world section does not
carry. F6 substitutes the destinations' **obstruction spheres**:
- every destination `o` with `obstruction_radius > 0`, its marker carried into `F` at `q(k₀ − 1)` as `C_o`;
- skipped when `S` lies inside it (`|S − C_o| < r_o`): the client checks for obstacles ahead, and a ship leaving a
  station's sphere must be able to jump (Green Glade's exterior pad lies inside its 8 km sphere);
- otherwise refusal 12 when the closed segment `[S, A]` comes strictly closer than `r_o` to `C_o`.

**Exact test** (µm, row F6-6's rounding of `S`, `A`, `C` to µm): `w = C − S`, `d = A − S`.
- `w · d ≤ 0`: the nearest point is `S`, compare `|w|² < r²`;
- `w · d ≥ d · d`: the nearest point is `A`, compare `|C − A|² < r²`;
- otherwise compare `|w|²|d|² − (w · d)² < r²|d|²` in 256-bit integers (`I256`, products of two `i128` below 2¹²⁶).

On the route: Hurston's sphere (1,008.9 km) is passed at the arrival point, 1,050 km from its centre; Green Glade's
contains `S`; Lorville's radius is 0.

### 6.3 The start speed (Declared reading of a Sourced field)

`v₀` is the ship's forward speed at the Engage order: `(Rᵀ u)ₓ` (row 6 of F4: the parent velocity rotated into the
body frame, half away), in v-units, clamped to `[0, E_v]`. The client reads the forward component of its IFCS vector
(§2.2); the clamp keeps stage one's law in its admitted direction (a ship flying backwards departs from rest).

### 6.4 The plan: the client's envelope on the tick lattice

The motion lattice is exact under integer acceleration: a per-tick displacement `u` (s-units) is a velocity of `u`
v-units. The plan is the client's envelope with its breakpoints moved to whole ticks:
- **Units.** `D_v = 60,000 · D_mm`, `E_v = 60,000 · E_mm` (v-units); `a₁ = 1,000 · A₁_mm`, `a₂ = 1,000 · A₂_mm`
  (µm/s², v-units per tick); `v₀` as §6.3.
- **Stage one** (row F6-2): `n₁ = ⌈(E_v − v₀) ÷ a₁⌉` (0 when `v₀ = E_v`). Ticks `j = 1 … n₁` accelerate by `a₁`,
  the last by the exact remainder `(E_v − v₀) − (n₁ − 1) a₁`, so the speed after stage one is exactly `E_v`.
- **Stage two** (rows F6-3, F6-4): `n₂ = max(1, round_half_away(120 (D_mm − E_mm) ÷ (A₁_mm + A₂_mm)))`, which is
  `60 T₂` rounded. Tick `j = 1 … n₂` accelerates by

  ```
  b_j = round_half_away( 60,000 (D_mm − E_mm) · (2 A₁_mm n₂ + (A₂_mm − A₁_mm)(2j − 1)) ÷ (n₂² (A₁_mm + A₂_mm)) )
  ```

  the exact mean, over tick `j`, of the client's linearly rising acceleration scaled so that the ramp spans exactly
  `n₂` ticks; the exact values sum to `D_v − E_v`. The last tick takes the remainder,
  `b_{n₂} = (D_v − E_v) − Σ_{j<n₂} b_j`, so the speed after stage two is exactly `D_v`.
- **The ramp** is the sequence of accelerations `a(1) … a(n₁ + n₂)` (stage one, then stage two), with speeds
  `v(0) = v₀`, `v(i) = v(i − 1) + a(i)`, and the accelerating half's distance `P(i) = Σ_{t ≤ i} v(t)`.
- **The half** `m` is the largest `i ≤ n₁ + n₂` with `2 P(i) ≤ L` (0 when `2 v(1) > L`): the client's "accelerate to
  half the distance, then mirror" (§2.2 "Short routes") decided on whole ticks.
- **The plateau**: `R = L − 2 P(m) ≥ 0`; `U = v(m)` when `m = n₁ + n₂` (cruise at `D_v`), else `U = v(m + 1)` (the
  next speed of the law, so `R < 2U`); `c = ⌈R ÷ U⌉` ticks (0 when `R = 0`), with displacements `q + 1` for the first
  `R mod c` ticks and `q = ⌊R ÷ c⌋` after (row F6-5). No plateau tick exceeds `U`.
- **The braking half** mirrors the ramp: its `t`-th tick moves `v(m + 1 − t)`, for `t = 1 … m`.
- **The leg** is `N = 2m + c` ticks; it moves exactly `2 P(m) + R = L`. Its speed profile is symmetric up to the
  plateau's split, and the speed after its last tick is `v₀` (the mirror of `v(0)`).
- **Computing it.** At the Engage order, by one pass over at most `n₁ + n₂ ≤ 2¹⁶` ticks (§9); stored in the leg as
  `(n₁, n₂, b_{n₂}, m, c, q, R mod c, v(m))`. During the leg, the next speed is one addition or subtraction of a
  closed-form acceleration (`a(i)` from `j` alone), so each tick is O(1).

**Against the client's continuous law** (Appendix B, computed by the brief's script; the PR's oracle recomputes them):

| Leg | Plan `N` (ticks, s) | Client total | Plan peak | Client peak |
|---|---|---|---|---|
| Golem, Green Glade pivot → Hurston arrival point (1,287,994.655 km), from rest | 1,158 (19.300 s) | 19.271 s | 150,785,973 m/s | 151,145,167 m/s |
| Gladius, same | 1,177 (19.617 s) | 19.596 s | 150,897,886 m/s | 151,172,081 m/s |
| C2 (Kama: `E` = 190,000 km/s, stage one alone exceeds half the route), same | 2,086 (34.767 s) | 34.779 s | 73,968,975 m/s | 74,067,000 m/s |
| Golem, 10 Gm (full ramp, 2,083 plateau ticks at `D`) | 3,599 (59.983 s) | 59.964 s | 219,200,000 m/s | 219,200,000 m/s |
| Golem, 30 km | 8 (0.133 s) | 0.108 s | 343,746 m/s | 555,539 m/s |

The plan runs up to two ticks longer than the continuous law (stage one fills a whole tick; the plateau rounds up);
the differences are the tick lattice's, and the tests bound them (§12).

### 6.5 Progress along the route

The leg holds `travelled` (route s-units, `0 … L`), `index` (ticks done, `0 … N`), `speed` (the last ramp or braking
displacement; `v₀` at departure, and plateau ticks leave it at `v(m)`) and a remainder `rem` per axis, 0 at
departure. A tick of the leg (stage 4q, §7.3):
1. its displacement `u` from the plan and `index + 1`: a ramp tick `speed + a(index + 1)`; a plateau tick `q` or
   `q + 1`; a braking tick `speed` for its first, then `speed − a(m + 2 − t)`;
2. for each axis (row F6-7): `t = Δᵢ u + remᵢ`; `posᵢ += ⌊t ÷ L⌋`; `remᵢ = t mod L` (Euclidean);
3. `velᵢ` = that tick's change of `posᵢ` (exact v-units); `travelled += u`; `index += 1`.

**Invariant:** `posᵢ = Sᵢ + ⌊Δᵢ · travelled ÷ L⌋` and `remᵢ = Δᵢ · travelled − L (posᵢ − Sᵢ)`. At `travelled = L`
the position is exactly `A`. Overflow: `|Δᵢ| · max u ≤ 2¹²⁶` is an engage-time bound (§9), and `rem < L < 2⁷⁶`.

**No per-cell work.** A tick of the leg is the fixed sequence above for that ship: no containment test, no link walk,
no grid crossing and no interest computation, whatever the speed or the distance. The test counts them (§12).

### 6.6 Abort (Declared motion, Sourced cooldown)

- **Accepted** while accelerating (`index ≤ m`) or on the plateau (`m < index ≤ m + c`), refused while braking
  (refusal 16). Applied at stage 1 of the tick it executes.
- **The cut.** Accelerating at `index = i`: `m := i`, `c := 0`, so braking mirrors the ramp from `v(i)`. On the
  plateau: `c := index − m`, so braking starts at the next tick from `v(m)`. The leg then ends after its braking
  half, at `travelled = 2 P(i)` (or `2 P(m)` plus the plateau done), short of `A`, on the same line.
- **The end** (drop-out): no reframe; the ship stays in the route frame at its exact position, with the exit
  velocity (§7.2) and zero angular velocity; event `QT_DROPPED`; Cooldown with §5.3's scaled length.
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
   auto-alignment, no rotation in transit; calibration already required `θ ≤` the process limit). The carried
   velocity is discarded: the leg sets it each tick.
4. The route (§6.1), the obstruction test (§6.2), the engage-time bounds (§9); any refusal undoes steps 1–3 (they
   are computed before anything is committed).
5. The plan (§6.4); `state = Transit`; event `QT_DEPARTED`.

The leg's first tick moves at stage 4q of the same tick `k₀`; its last tick is `k_a = k₀ + N − 1`.

### 7.2 Arrival (stage 6 of `k_a`)

- A full leg ends at `A` exactly. **The arrival reframe** carries the ship from `F` down to the destination's frame at
  `q(k_a)` (F5 §2.4's convention for stage 6):
  - **position** by the link algebra (`down` positions, F4 row 9), and **orientation** composed down the links;
  - **velocity: the exit velocity** `eᵢ = round_half_away(v₀ Δᵢ ÷ L)` (row F6-8), rotated down each link with
    `rotate_t` and **no `Ω × r` term** (row F6-9; **Declared**: the client moves the ship in its zone's coordinates, so
    it leaves quantum at `v₀` relative to the destination's frame, not with the frame's rotation subtracted; at
    Hurston's 1,050 km that term would be 739 m/s);
  - **angular velocity** 0;
  - the membership epoch and the ship's own frame epoch increment **once**, however many links the reframe crosses
    (Green Glade → Hurston: one link, star → Hurston). When the destination frame is `F`, nothing is reframed.
- **Exactly one event** `QT_ARRIVED` per full leg, at `k_a`, whether or not a reframe was needed.
- **A refused arrival reframe** (the admitted range, the depth limit, an exhausted epoch) ends the leg as a drop-out
  (`QT_DROPPED`, no epoch change, the ship at `A` in `F` with the exit velocity), and Cooldown starts. F5's stage-6
  rule takes over from the next tick. Tested.
- **Admission makes the route's arrival land in the destination's grid** (Sourced design rule, `sub_1455e3c30`): a
  destination in a body frame must have `|marker| + arrival radius ≤ grid radius` (Hurston: 1,050 km ≤ 2,000 km). So
  F5's membership rule agrees with the arrival frame, and F5's exit band is never reached by an arrival.
- **On the route** the Golem arrives 1,050 km from Hurston's centre, 50 km up, on the line from Green Glade, with
  velocity `v₀` along that line; gravity there is 1.802 m/s² (F5 §3.2), which every route ship bears.

### 7.3 The tick (F0's order, with F6's steps)

| Stage | A ship not in transit | A ship in transit |
|---|---|---|
| 1 commands | orders (§4), departure (§7.1) | orders (Abort); `UC_REFRAME` and `UC_THRUST` on it `DENIED`; `UC_DEMAND` latched as usual |
| 2 sample | F5 | F5 (computed, unused) |
| 3q quantum | spool, calibration, cooldown (§5) | — |
| 3 model step | F4/F5 | **skipped**: the model state is unchanged; the actuation summary is set to zero (mode SCM, every fraction 0) |
| 4 integration | F4 | **4q**: the leg's tick (§6.5) replaces it; no gravity, no aerodynamics |
| 5 contact | F4 | **skipped** |
| 6 frame transitions | F5's crossings | **F6's arrival or drop-out** on `k_a`; otherwise **nothing**: F5's crossings are skipped for a ship in Transit |

- **Gravity and atmosphere in transit (Declared):** none act. The client's envelope sets the position kinematically.
- **Stage 6 on `k_a`:** the arrival replaces F5's step for that ship on that tick; F5's loop applies from `k_a + 1`.
- **Ships carried in a transiting ship's frame** ride along (F4's carried children); they are not in transit
  themselves.
- **Order.** Stage 3q runs per ship in persistent-id order, after stage 2 for all; each reads only its own state and
  content (and the stage-1 snapshot of its frame chain), so ids never change outcomes. Events are emitted in that
  order, after the stage-1 events.

## 8. Publication, ABI and encoding

### 8.1 ABI v3.3 (`UC_CAP_QUANTUM` = 32,768)

- **`UC_QUANTUM` = 21** with `UcQuantumOrder` (§4.2), 24 bytes used of the 96.
- **`UcQuantum`** (104 bytes, `UC_QUANTUM_SIZE_V3_0`), one per ship, entity id order, an optional publication array
  under F1's extension rule (buffers and publication v3.3 cover it together; mixed coverage is `UC_INVALID`):

  | Field | Type | Meaning |
  |---|---|---|
  | `size`, `version` | `u32` ×2 | |
  | `entity`, `generation` | `u64` ×2 | |
  | `state` | `u32` | §4.1 |
  | `phase` | `u32` | in Transit: stage one 1, stage two 2, plateau 3, braking 4; else 0 |
  | `destination` | `u32` | `target` (ordinal + 1), or the leg's destination + 1 in Transit |
  | `flags` | `u32` | bit 0 calibrated, bit 1 within the process angle, bit 2 within the warning angle, bit 3 delay elapsed, bit 4 within an obstruction radius, bit 5 aborted leg |
  | `spool`, `spool_ticks` | `u32` ×2 | |
  | `calibration_ppm` | `u32` | progress ÷ requirement in ppm, truncated, at most 10⁶ |
  | `route_frame` | `u32` | `F` in Transit (which may be the root frame, 0); 0 otherwise, and meaningful only in Transit |
  | `departure_tick`, `arrival_tick`, `cooldown_end` | `u64` ×3 | `arrival_tick` = `k₀ + N − 1` of the current plan |
  | `travelled_mm`, `length_mm` | `i64` ×2 | `⌊travelled ÷ 3,600,000⌋`, `L ÷ 3,600,000` (row F6-15) |
  | `speed_mm_s` | `i64` | the last tick's displacement in mm/s, half away |

- `UcBuffers` v3.3 (136 bytes: the quantum pointer, capacity and stride) and `UcPublication` v3.3 (136 bytes:
  `quantum_count` and a reserved word). Sizes published in the header; layout asserts in Rust and C (`UcQuantum`:
  8 + 16 + 8 × 4-byte fields + 3 ticks + 3 `i64` = 104 bytes).
- **Events** (`UcEvent`, codes from 64, after the command events of the tick, `actor` and `request_id` 0):
  `QT_SPOOLED` 64, `QT_CALIBRATED` 65, `QT_CALIBRATION_LOST` 66, `QT_DEPARTED` 67, `QT_ARRIVED` 68, `QT_ABORTED` 69,
  `QT_DROPPED` 70, `QT_READY` 71. `World::advance` returns them (`quantum::Event { entity, generation, code }`) in
  emission order; `Ruleset::CoreEvent` stays `Never` (the world, not the per-entity step, emits them).
- **The receipt's `result`** carries the refusal code of a `DENIED` `UC_QUANTUM` (§4.4); 0 otherwise.
- `cbindgen` regenerates the C header; the game's records and the RPC snapshot gain the quantum view (it compiles and
  its corpus run equals `uc-bot`; presentation is F9's).

### 8.2 Registry encoding 4, checkpoint v6 (`UCN1CP06`)

Each ship row gains, after its model state, the `QuantumState` in this order (little-endian):
`state u32`, `spool u32`, `target u32`, `target_tick u64`, `calibration u64`, `calibrated u32`, `cooldown_end u64`,
`leg flag u32`, and when the flag is 1: `route_frame u32`, `destination u32`, `departure_tick u64`, `start [i128; 3]`,
`delta [i128; 3]`, `length i128`, `v0 i64`, `n1 u32`, `n2 u32`, `b_last i64`, `m u32`, `c u32`, `q i64`,
`q_plus u32` (`R mod c`), `v_m i64`, `index u32`, `speed i64`, `travelled i128`, `rem [i128; 3]`, `aborted u32`.

- 44 bytes always, plus 260 for a leg. The state hash covers it; the golden encoding test
  (`canonical_encoding_golden_bytes`) gains a ship in Transit, written from this specification.
- **Restore validates** (refusing on any failure): `state` ≤ 4, the leg present exactly in Transit; `spool <
  spool_ticks` in Spooling, `= spool_ticks` in Spooled, 0 otherwise; `target` ≤ the destination count, 0 in Transit
  and Cooldown, and `target_tick = 0` without a target; `calibration` ≤ the asset's `max_ppm` and 0 in Transit and
  Cooldown; `calibrated` ∈ {0, 1}; `cooldown_end` non-zero exactly in Cooldown; in
  Transit the ship's frame is `route_frame`, `index ≤ 2m + c`, `0 ≤ remᵢ < length`, `travelled ≤ length`; the plan
  equals its recomputation from `(content, v0, length)` (for an aborted leg: `m ≤ m₀`, and `c ≤ c₀` when `m = m₀`, else
  `c = 0`); `speed` and `travelled` equal the plan's values at `index` (one pass over at most `2m ≤ 2¹⁷` ramp and
  braking ticks, the plateau in closed form); and the position satisfies `L (posᵢ − Sᵢ) + remᵢ = Δᵢ · travelled`
  exactly (`I256`).
- `UC_CHECKPOINT_MAX_BYTES` grows by 304 bytes per live entity (every ship in Transit); the published ceiling is
  re-derived.
- `RULES_VERSION` becomes 4.

## 9. Admission and engage-time bounds

**At session creation** (`Content::new`), per ship asset, from the quantum section's `normal` profile (PR 1 admits
the `spline` profile by the same rules; PR 3 uses it). A failure refuses the content with the ship, the profile and the
field named.

| Field | Admitted | Why |
|---|---|---|
| `drive_speed_mm_s` `D` | `1 ≤ D ≤ 2⁴⁶` | `D_v = 60,000 D < 2⁶²` |
| `engage_speed_mm_s` `E` | `0 ≤ E ≤ D` | stage two rises |
| `stage_one_accel_mm_s2`, `stage_two_accel_mm_s2` | `1 ≤ A ≤ 2⁴⁰` | `b_j`'s product below 2¹²⁰ |
| `n₁(v₀ = 0) + n₂` | `≤ 2¹⁶` ticks | the plan's pass and restore's check are bounded |
| `spool_up_us`, `cooldown_us`, `calibration_delay_us` | `0 ≤ t ≤ 2³²` µs | tick counts fit `u32`; the abort cooldown's product below 2¹⁰⁰ |
| `calibration_rate` | finite, `> 0`, `rate_ppm ≤ 2⁴⁰` | progress per tick below 2⁶⁰ |
| `min_` / `max_calibration_requirement` | finite, `0 ≤ min ≤ max`, `max_ppm ≤ 2⁵⁰` | |
| `calibration_process_angle_limit`, `…warning…` | finite, `0 ≤ process ≤ warning ≤ 180` | the cosine limits are ordered |
| `jump_range` | finite, `> 0` | the requirement's divisor |

Per destination (world section):

| Field | Admitted | Why |
|---|---|---|
| `arrival_radius_um` | `> obstruction_radius_um ≥ 0`, `≤ 2⁵⁰` | the arrival point is outside its own obstruction sphere; F3's sphere cap |
| a destination in a body frame | `|marker| + arrival radius ≤` the body's grid radius | the client's design rule (§7.2) |
| `frame` | a content frame of the bundle | |

Per destination also: **at most one destination per frame**, so a body's obstruction sphere is one record's.

**At the Engage order** (refusal 13, nothing committed):
- `S`, `M`, `A` and every obstruction centre within `2⁶¹` µm of the route frame's origin per axis, so every
  difference is at most 2⁶² µm per axis and every sum of three squares below 2¹²⁶;
- `L > 0`;
- `max |Δᵢ| · max(v(m), q + 1, v₀) ≤ 2¹²⁶` (one exact `u128` product): neither the progress step nor the exit
  velocity can overflow.

The route passes with room: its coordinates are below 2⁵⁴ µm and its product below 2¹¹⁸.

## 10. Rounding rows added to F4's and F5's tables

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F6-1 | `v₀ = (Rᵀu)ₓ`, clamped to `[0, E_v]` | Engage | F4 row 6 | `≤ E_v < 2⁶²` |
| F6-2 | `n₁ = ⌈(E_v − v₀) ÷ a₁⌉`; the last stage-one tick the exact remainder | Engage | ceiling; exact | `n₁ ≤ 2¹⁶` |
| F6-3 | `n₂ = max(1, 120 (D − E) ÷ (A₁ + A₂))` | Engage (and admission) | half away | `≤ 2¹⁶` |
| F6-4 | `b_j`; the last stage-two tick the exact remainder | Engage, then per braking tick | half away; exact | product `< 2¹²⁰`, divisor `< 2⁷³` |
| F6-5 | `m`, `c = ⌈R ÷ U⌉`, `q = ⌊R ÷ c⌋`, the first `R mod c` ticks `q + 1` | Engage | exact search; ceiling, floor | `L < 2⁷⁶` |
| F6-6 | route geometry: `d`, `e` = s-units ÷ 3,600; `ρ`, `L` floor square roots; `A = M + 3,600 d r ÷ ρ`; the obstruction test in µm | Engage | half away; floor | `|dᵢ| ≤ 2⁶²`; `3,600 dᵢ r < 2¹²⁴`; `L < 2⁷⁵`; `I256` below 2²⁵³ |
| F6-7 | progress: `⌊(Δᵢ u + remᵢ) ÷ L⌋`, Euclidean remainder | each transit tick | floor (exact at `L`) | `< 2¹²⁷` |
| F6-8 | exit velocity `v₀ Δᵢ ÷ L` | arrival, drop-out | half away | `< 2¹²⁶` |
| F6-9 | the arrival reframe: positions and orientation by F4 row 9; velocity by `rotate_t` per link, no cross term | arrival | F4 rows 6, 9 | F4's link bounds |
| F6-10 | ticks from µs: `t × 60 ÷ 10⁶`, at least 1 for spool and cooldown | admission | half away | `< 2²⁶` ticks |
| F6-11 | the f32 fields → ppm (`rate`, `min`, `max`); the angle limits → `round(10⁶ cos(θ π ÷ 180))` | admission | half away from the exact f32 value; binary64 `libm::cos` once, then half away | §9 |
| F6-12 | `cos_ppm = 10⁶ (f · w′) ÷ (2³⁰ ⌊√Σw′²⌋)`, `w′ = w >> σ` | stage 3q | arithmetic shift; floor square root; half away | `< 2¹¹²` |
| F6-13 | the requirement: `min + (max − min) × clamp(distance ÷ range)` | stage 3q | binary64 in the written order, half away once | `≤ max_ppm` |
| F6-14 | calibration step `rate_ppm cos_ppm ÷ (60 × 10⁶)`; the abort cooldown `cooldown_us × 60 × u ÷ (10⁶ D_v)` | stage 3q; abort | half away | `< 2⁶⁰`; `< 2¹⁰⁰` |
| F6-15 | publication: `travelled_mm`, `length_mm` (floor), `speed_mm_s` (half away), `calibration_ppm` (truncate) | each publication | as stated | |

## 11. Determinism

Everything that enters state is an exact integer. The two `f64` paths are admission-time cosines (F6-11) and the
calibration requirement (F6-13); each is binary64 `+ − × ÷` and `libm::cos` in a written order, rounded once into an
integer, under F4's and F5's contract (no FMA, SSE2 on both targets, pure-Rust `libm`). The plan is a function of
integers; the progress step is integer arithmetic with an exact invariant; the departure and arrival use F4's and F5's
link algebra.

**Witnesses** (`scripts/check_determinism.ps1`, a `uc-conformance` line each): the plan's `(n₁, n₂, m, c, q, N)` and
the arrival position for the five legs of §6.4's table on the synthetic profiles; the cosine limits for the three
route drives' angles; `cos_ppm` at 0°, 5°, 8°, 90°, 180° and one s-unit off-axis at 2⁸⁶; the requirement at
`jump_range` = the f32 maximum, 1 m and a distance equal to it; the obstruction predicate at its boundary cases (§12);
every corpus case's quantum event lines.

## 12. Tests and exit checks

### PR 1

- **`uc-pack`:** the quantum section round-trips; refusals: a non-finite f32 field, trailing bytes, an unknown schema;
  a bundle whose ship lacks it is refused under the new requirements (`UC_INCOMPATIBLE`), and an older pack with kind 3
  only is refused (F0's test).
- **Archive test** (`cargo test -p scviewer-core --test quantum_data -- --ignored`): for the Golem, C2 and Gladius,
  every field of both profiles and the top-level leaves equals the record (the f32 bits exactly; F2's converted fields
  equal `Flight::quantum`'s); the inventory checked both ways against `scviewer schema SCItemQuantumDriveParams` and
  `SQuantumDriveParams`; prints the Golem table of §1. Equal section digests on both targets (decode and re-encode).
- **Admission** (`uc-rules`): each bound of §9 at its edge (admitted) and one past it (refused, naming the field);
  `n₁ + n₂` at 2¹⁶ admitted and 2¹⁶ + 1 refused; a destination with `arrival = obstruction` refused; a body
  destination whose arrival reaches one µm beyond its grid refused, at the grid admitted.
- **Regression.** Every existing test and corpus case passes with the re-written fixtures; the corpus goldens change
  only by the bundle digests (reviewed as such).
- **Prep.** `c2_hangar`, `golem_showcase` and `phase1_route` re-prepped and deep-checked (`scenario-verify`).

### PR 2

**The state machine.**
- Every row of §4.3 and every refusal of §4.4, each with its receipt (`APPLIED`, `DENIED` with the code, `STALE`) and
  the unchanged state for a refusal; orders by a stale pilot tuple; `UC_BAD_COMMAND` admissions.
- Spool: 318 ticks for the Golem; Unspool resets calibration; Spool refused in Cooldown and Transit.
- Calibration (a ship turned in place by a scripted angular velocity): progress at 0° and at 5° (300 and 302
  ticks); a stall between 5° and 8° (progress constant); a reset beyond 8° (`QT_CALIBRATION_LOST`); the delay (no
  progress before `target_tick + 90`); no progress inside an obstruction radius; a retarget resets.
- The requirement equals `min_ppm` for the f32-maximum range, and for a synthetic 1 m range at 1 m equals `max_ppm`.
- Cooldown: 864 ticks after arrival; the abort scaling at a known speed; `QT_READY` and Idle afterwards.

**The plan and the leg.**
- **An independent oracle** (a separate implementation in the test support, from §6.4's formulas, in `i128` and
  `I256` without sharing code with `quantum.rs`) gives `n₁, n₂, m, c, q, N` and every tick's displacement for the five
  legs of §6.4 and for random profiles within §9's bounds; the rules match it exactly.
- **Against the client's continuous law** (binary64 reference of §2.2, including both short-route roots): the
  plan's duration is within `[−1, +3]` ticks of the continuous total, and its peak speed within `2 a(m + 1)` of the
  continuous peak, for the five legs and 1,000 random routes from 1 km to 40 Gm (reported, and gating on those bounds).
- **Exactness:** every full leg ends at `A` exactly; every tick satisfies §6.5's invariant (checked with `I256`); the
  speed profile is symmetric (the `t`-th braking displacement equals the `(m + 1 − t)`-th ramp displacement); the speed
  after the last tick is `v₀`.
- **Plateau and short routes:** `c = 0` (an `L` with `R = 0`), `c = 1`, `c = 2`; `m = 0` (a route shorter than
  `2 v(1)`); a full ramp with a long plateau; `v₀ = E_v` (`n₁ = 0`).
- **Abort:** at the first ramp tick, mid-ramp, at `m`, on the plateau's first and last tick; refused while braking and
  outside Transit; the drop-out position equals the oracle's on the route line, no epoch moves, `QT_DROPPED` once, the
  scaled cooldown.
- **Bounds at engage:** each of §9's engage-time bounds at its edge and one past it (refusal 13); the progress product
  at 2¹²⁶ admitted and 2¹²⁶ + 1 refused (synthetic `Δ` and speed).
- **No per-cell work** (F0's exit): with a counter per stage-6 crossing evaluation, per link walk and per containment
  test (as F5's `spin_evaluations`), a ship in Transit adds zero to each on every transit tick, and the transit step's
  operation count is the same at the first ramp tick, at `D` on a 40 Gm plateau and while braking.

**Departure and arrival.**
- **Arrival into a spinning body frame:** the synthetic world fixture (`uc-pack/fixtures/world.json`) gains a station
  frame and destination on the planet's line (Green Glade's arrival 24 km and obstruction 8 km; the planet's arrival
  1,050 km and obstruction 1,008.9 km). A Golem-profile ship 1 km out from the station, aligned, at rest:
  - departure from the station frame to the star frame, one membership increment, `QT_DEPARTED`;
  - the plan: `n₁ = 1`, `n₂ = 757`, `m = 578`, `c = 2`, `N = 1,158` (Appendix B's oracle values for
    `L = 1,287,993,655 m`);
  - arrival at `k₀ + 1,157`: the ship in the planet's frame, its position the analytic arrival point rotated by
    `q(k_a)` within the link bound (F5 §2.4), its velocity the exit velocity rotated without the cross term, angular
    zero; **exactly one** membership increment and **exactly one** `QT_ARRIVED` for the leg;
  - F5's crossings did not run for the ship during the leg (the counter) and do not move it after (it is inside the
    grid);
  - the planet's gravity applies from `k_a + 1`, and a reference-model Golem holds there.
- **Refusals with geometry:** refusal 7 just inside the planet's obstruction radius and admitted on it; 8 from the
  hangar frame; 9 from a ship frame; 10 within the arrival radius and admitted one µm beyond; 11 targeting the city
  from the star frame; 12 with a path grazing the planet's obstruction sphere one µm inside, admitted at the radius,
  and a start inside a sphere skipped; 14 with a departure reframe beyond the admitted range.
- **A refused arrival reframe** (an exhausted membership epoch, restored) gives `QT_DROPPED` at `A` in the route
  frame; F5's entry commits the next tick when it can.
- **Which tick:** the departure reframe reads `q(k₀ − 1)`, the arrival `q(k_a)`; checkpoints at `k₀ − 1`, `k₀`,
  `k₀ + 1`, at the ramp's end, on the plateau, at the first braking tick, at `k_a − 1`, `k_a` and `k_a + 1`, restored
  and stepped, give publications, events and state hashes identical to the uninterrupted run.
- **Swapped ids** give the same outcomes; a passenger carried in a transiting ship stays carried.
- **Seam:** the quantum cases replay under the substitute model with the same leg (transit is model-independent: the
  positions and the arrival are identical under both models, byte for byte, from `k₀` to `k_a`).

**ABI.** `UC_QUANTUM` round trip and admission refusals; the v3.3 buffers and publication, mixed coverage
`UC_INVALID`, a v3.2 caller still served (its prefix); the `UcQuantum` fields at each phase; the C header's layout
asserts; the game builds and its corpus run equals `uc-bot`.

**Corpus** (`uc-conformance/src/scripts.rs`; goldens per model; `check_determinism.ps1` equal on both targets):
- model-independent: `quantum-states` (orders and refusals), `quantum-calibration`, `quantum-leg` (the fixture's
  route with the Golem's profile: spooled at 318, calibrated at 390, departure at 391, arrival at 1,548; 1,600 ticks,
  restore inside the ramp), `quantum-short`, `quantum-long` (a plateau), `quantum-abort`, `quantum-refusals`;
- every case prints its quantum events (`quantum <case> <tick> <code> <entity>`) and counts; `quantum-leg` asserts one
  `QT_ARRIVED`.

**The real route** (archive, Windows and Linux; `viewer/verification/WP-F6.md`):
- `uc-bot --quantum-route BUNDLE` on the prepared `phase1_route` bundle: creates the Golem 100 m above Green Glade's
  exterior pad, aligned with Hurston, at rest; Spool and Target at tick 1; Engage when calibrated; prints each event, the
  plan, the arrival tick, the arrival position in Hurston's frame (mm) and the state hash.
- Run by `scripts/check_determinism.ps1 -QuantumRoute <bundle>` (`build_linux.ps1` passes it to the Linux `uc-bot`):
  every line equal on both targets. **F0's exit check: the arrival tick and the state hash equal on Windows and Linux,
  and equal to the oracle's arrival tick.**
- Expected (oracle, to be confirmed by the run): Spooled at tick 318, calibrated at tick 390 (90 delay + 300), departure
  at 391, `N` within one tick of 1,158, cooldown 864 ticks.

**Cost** (§2.4 of the PU design): µs per entity-tick on Windows and Arch, 1,000 ships in transit and 1,000
calibrating, beside F4's and F5's figures, against 3 µs at p99; the engage pass reported separately (≤ 2¹⁶ steps).

## 13. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| 128 m interest cells (re-registered) | the disposition's "quantum progress along the route with explicit arrival crossings" is implemented: a route identity `(destination, F, S, A)`, progress as a per-tick integer along it, one arrival crossing evented once; the 27-cell neighbourhood stays deferred to Phase 3 | **adopt** (WP-F6) |
| Quantum section | kind 6 schema 1: both profiles and every scalar leaf of `SCItemQuantumDriveParams` (Appendix A); F2's units for F2's fields, raw f32 bits for the rest; required of every ship | storage units WP-F2's; layout **Sourced** (`sub_145641070`); the move from kind 3 **Declared** (amends WP-F0, WP-F1) |
| Quantum states and orders | Idle, Spooling, Spooled, Transit, Cooldown; Spool, Unspool, Target, ClearTarget, Engage, Abort under the pilot fence; refusal codes 1–17; after cooldown Idle, unspooled, untargeted | state names **Sourced** (`sub_1455cd770`); our machine **Declared** |
| Travel law | five segments: `A₁` to `E`, a linear acceleration ramp `A₁ → A₂` to `D`, cruise, the two mirrored; short routes accelerate to half the distance | **Sourced** (`sub_144dd3dd0`, `sub_144dd5950`, `sub_144db5110`, `sub_144db4f80`, `sub_144d8fb80`); the last segment's sign inferred |
| The plan on ticks | §6.4: `n₁ = ⌈(E_v − v₀) ÷ a₁⌉`, `n₂ = round(120 (D − E) ÷ (A₁ + A₂))`, per-tick mean accelerations, last ticks exact; the half `m`, the plateau `c = ⌈R ÷ U⌉` never above `U`; `n₁ + n₂ ≤ 2¹⁶` | **Declared** (the lattice's form of the sourced law) |
| Progress | `pos = S + ⌊Δ travelled ÷ L⌋` per axis with an exact remainder; `L` the route length rounded once to µm | **Declared** |
| Arrival point | on the line from the marker to the ship at the arrival radius; no lateral offset | line **Sourced** (`sub_1455a1b50`); radius field inferred; offset 0 **Declared** (client cvars `v_qdrive.maxArrivalDelta`, `…DistanceForDelta`, random) |
| Route frame and fixed marker | the lowest common ancestor; the marker must be fixed in it (refusal 11) | **Declared** |
| Start and exit speed | `v₀` the forward speed clamped to `[0, E]`; exit velocity `v₀` along the route; arrival velocity rotated without `Ω × r`; angular 0; orientation held | `v₀`'s source **Sourced** (`sub_14562c220`), its reading **Declared**; the rest **Declared** |
| Transit | no gravity, aerodynamics, contact or F5 crossings; no model step; actuation published as zero | **Declared** |
| Spool | `round(60 spoolUpTime)` ticks, linear | field **Sourced**; law **Declared** |
| Calibration | requirement `min + (max − min) clamp(distance ÷ jumpRange)`; progress `cos θ × rate × dt` within the process angle, stall to the warning angle, reset beyond; power ratio 1; the delay after targeting; not in an obstruction radius; not in cooldown | law **Sourced** (`sub_14567c030`); `jumpRange` as the range inferred; power, delay and cooldown **Declared** |
| Cooldown | `round(60 cooldownTime)` ticks after arrival; after an abort scaled by speed ÷ drive speed | **Sourced** (`sub_145651dc0`) |
| Restrictions | within obstruction radius of the nearest body ancestor's destination; `Interior` frames; ship frames; within the arrival radius; fuel, power, towing, interdiction and jump points not modelled | flags **Sourced** (`sub_1455fbf10`, `sub_1455deec0`, `class_148aaf098__vf239`, `__vf240`); their geometry **Declared** |
| Path obstruction | the segment `[S, A]` against every destination's obstruction sphere, spheres containing `S` skipped, exact in `I256` | **Declared** (the client raycasts quantum obstacle entities) |
| Abort | accepted accelerating or on the plateau; braking mirrors from the current ramp tick; drop-out in the route frame | **Declared** (the client's emergency state not traced) |
| Admission and engage bounds | §9 | **Declared** |
| Body destinations | `|marker| + arrival ≤` grid radius | **Sourced** design rule (`sub_1455e3c30`) |
| Events | `QT_*` codes 64–71, after the tick's command events | **Declared** |
| ABI v3.3, encoding 4, checkpoint v6 | `UC_QUANTUM` 21, `UcQuantum` 112 bytes, `UC_CAP_QUANTUM`; the ship row's quantum state; `RULES_VERSION` 4 | **Declared** |
| Rounding | rows F6-1 to F6-15 | **Declared** |
| Drive multipliers | `driveSpeed`'s multiplier 1 (full power, no crafting modifiers) | **Declared** (the client multiplies by a drive field, `sub_144d8fb80`) |

## 14. What stays Declared

| Item | § | Trigger | Consequence |
|---|---|---|---|
| Kind 6 now, kind 3's quantum carried unread | 3 | always | two copies of F2's fields until a flight schema drops them; the archive test keeps them equal |
| Spool linear | 5.1 | a client spool curve | spool time is exact, its shape may differ |
| Calibration delay after targeting | 5.2 | the client applies the delay elsewhere | calibration starts 1.5 s later or earlier than the client's |
| Power ratio 1 | 5.2 | a ship below full power | calibration is faster than the client's would be |
| No calibration in cooldown | 5.2 | a pilot calibrating during cooldown | the client may be ready sooner after a leg |
| After cooldown: Idle, unspooled, untargeted | 4.3 | consecutive jumps | the pilot spools and targets again |
| Tick-lattice plan | 6.4 | always | the duration within [−1, +3] ticks, the peak within two ticks' acceleration of the client's |
| Plateau never above `U` | 6.4 | `R` just above `U` | one or two ticks below the peak speed mid-route (the fixture: two ticks at 0.67 `U`) |
| Lateral arrival offset 0 | 6.1 | several ships to one destination | they arrive on one line; the client spreads them (F7's pads separate them later) |
| Route frame, fixed marker | 6.1 | a destination below a spinning link from the route frame | refused (11) until PR 3 |
| Obstruction spheres for the client's obstacle raycast | 6.2 | obstacles not in the world section; a start inside a sphere | a path the client would refuse may pass, or the reverse; a start inside a sphere is never refused by it |
| `v₀`'s reading and clamp | 6.3 | a ship departing backwards or faster than `E` | it departs from rest, or at `E` |
| No rotation in transit, no auto-alignment | 7.1 | the client aligns the ship before departure | the ship keeps the attitude calibration accepted (within 5°) |
| Exit velocity without `Ω × r` | 7.2 | arrival into a spinning frame | the ship arrives at `v₀` relative to the body; the inertial carry would add 739 m/s at Hurston's arrival radius |
| Transit ignores gravity, air and contact | 7.3 | always | as the client's kinematic envelope |
| Abort by mirrored braking | 6.6 | an abort in transit | the drop-out point is the mirror's; the client's emergency motion may stop elsewhere |
| Restriction geometry (codes 7–9) | 4.4 | a ship near a body, in a hangar, carried | refused as the client's flags say, by our frame tests |
| Arrival radius as the arrival distance | 2.3 | the client reads another field | arrival points move by the difference |
| `jumpRange` as the calibration range | 2.4 | the client reads another field | the requirement may differ for drives with a finite range (none on the route) |
| Bounds and rounding | 9, 10 | content or routes beyond them | refused at creation or at Engage |

## 15. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `WP-F0-phase1-plan.md` "Flight-model seam" → "Pack data" | the quantum drive moves to kind 6 now; kind 3's `quantum` stays carried and unread; the ship requirement `(quantum, 1)` is the ruleset's, not the model's |
| 1 | `WP-F1-entity-registry.md` §"Content" | F6 adds the pair `(quantum, 1)` (was "F6 therefore adds no pair") |
| 1 | `WP-F2-flight-data.md` §2 "Quantum" | the rules read kind 6; F2's fields are mirrored there and checked equal |
| 1 | `docs/pu/simulation-pack.md` | kind 6, schema 1, its fields and writer |
| 1 | `docs/04-persistent-universe.md` §4 | the quantum-section row |
| 2 | `WP-F0-phase1-plan.md` row F6 | the exit check names the route bundle's witness and the oracle; the trip's last leg per owner question 1 |
| 2 | `WP-F5-gravity-atmosphere.md` §2.5 | stage 6 skips ships in Transit; the arrival replaces F5's step on `k_a` |
| 2 | `WP-F3-world-pack.md` §5.4 | the arrival geometry, declared by F6 (§6.1) |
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

Computed for this brief by an exact (BigInt) implementation of §6.4 and a binary64 integration of §2.2; the PR's
oracle recomputes them independently. `L` from Green Glade's pivot to Hurston's arrival point is 1,289,044.655 −
1,050 = 1,287,994.655 km; the fixture's leg (1 km out from the station) is 1,287,993.655 km.

| Leg | `n₁` | `n₂` | `m` | `c` | `N` | `v(m)` (v-units) | `q` |
|---|---|---|---|---|---|---|---|
| Golem, pivot | 1 | 757 | 578 | 2 | 1,158 | 9,047,158,375,559,872 | 5,088,177,596,463,752 |
| Golem, fixture | 1 | 757 | 578 | 2 | 1,158 | 9,047,158,375,559,872 | 5,086,377,596,463,752 |
| Gladius, pivot | 1 | 616 | 588 | 1 | 1,177 | 9,053,873,160,401,931 | 5,558,677,178,192,252 |
| C2, pivot | 2,677 | 4,243 | 1,042 | 2 | 2,086 | 4,438,138,500,000,000 | 3,901,151,250,000,000 |
| Golem, 10 Gm | 1 | 757 | 758 | 2,083 | 3,599 | 13,152,000,000,000,000 (`D_v`) | 13,150,138,921,844,734 (164 ticks `q + 1`) |
| Golem, 30 km | 1 | 757 | 3 | 2 | 8 | 20,624,737,819,649 | 22,937,305,663,005 |

Golem, first accelerations (v-units per tick): `a(1)` = 90,000,000,000 (stage one's single tick, 0 → 1,500 m/s);
`a(2) = b₁` = 10,257,956,517,346; `b₇₅₇` = 24,489,493,945,007.
