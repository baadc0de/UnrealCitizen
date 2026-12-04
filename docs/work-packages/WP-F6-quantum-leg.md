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

1. **PR 1 — the quantum section and world schema 3.** World schema 3 carries each destination's `on_parent_surface`
   (§3.1; review r4, finding 1). Kind 6 (`quantum`) schema 1 for every ship (§3): both drive profiles, every scalar
   leaf of `SCItemQuantumDriveParams`, the tank; the writer in `sim-pack`, the archive test checked against the record
   schema both ways; the ruleset's ship requirement `(quantum, 1)`; the rules' admission of every field F6 reads (§9);
   F10's `scenario-verify` and its contract requiring `vehicle, flight, quantum` of each vehicle pack (§3.2; review
   r5, finding 3); every committed fixture and the prepared scenarios' packs re-written. No behaviour changes.
   Acceptance: §12 PR 1.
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
  | `jumpRange` (drive) | 3.4028230607370965 × 10³⁸ (f32 bits `0x7f7ffffd`, not `f32::MAX`) | `disconnectRange` (drive) | 20,646 m |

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
  (below). The cvar is registered with the value 0 (`sub_145643e30`; that the third registration argument is the
  default is **inferred**), so by default calibration runs during spooling; F6 follows that default (§5.2). Per update:
  - the **requirement** is `minCalibrationRequirement + (max − min) × clamp(distance ÷ range, 0, 1)`, where the range is
    a drive field at offset 372 of the drive's parameters, **inferred** to be `jumpRange`. The arrival-point code caps
    the target distance by the same field: a target farther than it is replaced by the point at that distance on the
    line, so a finite-range drive jumps partway (§6.1 declares F6's refusal instead). The route drives' `jumpRange` is
    just below the f32 maximum (the Golem's bits `0x7f7ffffd`), so their requirement is the minimum and the cap never
    applies;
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
    heat: [u32; 5],                         // QuantumDriveHeatParams, f32 bits, carried; indices below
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
    effects: [u32; 11],                                   // the VFX* and ShaderNode* leaves, f32 bits, carried; indices below
}
```

- **Array indices, fixed by this brief** (review r3, finding 14; the wire order is the schema's declaration order,
  which the archive test checks against the LIVE schema, not the JSON printer's alphabetical order):
  - `heat`: 0 `preRampUpThermalEnergyDraw`, 1 `rampUpThermalEnergyDraw`, 2 `inFlightThermalEnergyDraw`,
    3 `rampDownThermalEnergyDraw`, 4 `postRampDownThermalEnergyDraw`;
  - `effects`: 0 `VFXSpoolEndVelocity`, 1 `VFXPinchEffectTime`, 2 `VFXPinchMaxVelocity`, 3 `VFXEntryFlashVelocity`,
    4 `VFXTrailStartVelocity`, 5 `VFXTravelEffectStartVelocity`, 6 `VFXTravelEffectEndVelocity`,
    7 `VFXExitEffectVelocity`, 8 `ShaderNodeEngageVelocity`, 9 `ShaderNodeShutdownVelocity`,
    10 `ShaderNodeMaxStrengthVelocity` (the declaration order of `StarCitizen.exe 4.10.201.48085 sub_145641070`).
  The writer and the decoder are tested with five (and eleven) distinguishable values, each found at its index.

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
- **Re-written content.** `uc-pack/fixtures/` gains `quantum.json` (the Golem's values, both profiles, with its
  extracted `jump_range` bits **`0x7f7ffffd`** pinned, not `f32::MAX` = `0x7f7fffff`, which changes the bytes and the
  digest; review r4, finding 14; `f32::MAX` stays a separate synthetic admission witness); the toy bundle and every
  corpus bundle gain it; the prepared scenarios (`c2_hangar`, `golem_showcase`, `phase1_route`) are re-prepped
  (`UnrealCitizenEditor -run=SCPrepare`), and their digests change.
- **Kind 3 and kind 6 agree in every built-in bundle** (review r18, finding 1). The kind-3 flight fixture
  (`uc-pack/fixtures/flight.json`) copies its normal profile into its spline profile, so with `quantum.json` added the
  Golem would carry two spline speeds under one asset id (219,200,000,000 mm/s in kind 3, 500,000,000 in kind 6). PR 1
  makes `flight.json`'s quantum block equal to `quantum.json`'s overlapping fields: the drive and tank names, both
  profiles' F2 fields (the spline profile from the Golem's `splineJumpParams`: 500,000 m/s, 250 and 50,000 m/s², 4 s
  spool, 10 s cooldown, and its engage speed and delay as extracted), the disconnect range and the tank capacity
  (updating any F2 test that names the old fixture values). A test then compares, for every ship of every built-in
  bundle (the toy, the world toy and, from PR 2, the route bundle), each kind-3 field that kind 6 mirrors, before the
  bundle's digest is frozen. The archive test's equality (§12 PR 1) checks the extractor; this one checks the
  committed fixtures the corpus uses. PR 2's twins keep the agreement: the zero-delay ship sets
  `calibration_delay_us` = 0 in **both** its kind-3 and kind-6 sections (its `jumpRange` twin differs only in a field
  kind 3 does not carry). That the rules read kind 6 alone stays a separate, synthetic test: a content whose kind 3
  disagrees with its kind 6 behaves as its kind 6 says.
- **`docs/pu/simulation-pack.md`** gains the kind-6 row and world schema 3.

### 3.1 World schema 3: a destination's surface flag (PR 1; review r4, finding 1)

PR 2 must tell a destination on its parent's surface (Lorville) from a body (Hurston, a moon) and from a station. The
client's own data says it: each destination's `StarMapObject` names a `StarMapObjectType` record whose
`onParentSurface` field F3's extractor already reads to decide the marker's provenance (`world_pack.rs`), but does not
store. **World schema 3** (kind 4) appends to each `Destination`:
- `on_parent_surface: bool`, the type record's field as authored, with a provenance note naming the type record
  (Sourced);

and nothing else. **Schemas 1 and 2 keep their wire layout** (review r10, finding 6: both old readers decode the same
`Vec<Destination>` type, so appending the field to it would change the bytes they consume): the schema-3 destination
is a new wire type, and schemas 1 and 2 decode and encode the old destination layout, their in-memory flag absent
(`None`). PR 1 gates each old schema with **pre-PR-1 bytes that contain a destination** (written by the writer at
`b3f1d64` and committed as synthetic binary fixtures): exact decode, and byte-identical re-encode; a round trip through
the revised writer alone cannot show this. So schemas 1 and 2 still decode; the rules require schema 3 of a bundle that has a world section (a
schema-2 world is refused at session creation, naming the section and its schema, as F5 did for schema 2). The writer
is F3's extractor; the archive test prints Lorville `true`, Hurston `false`, Green Glade `false`. Every committed world
fixture's destinations gain the field (`world.json`'s planet `false`; `body.json` has no destination, and its world
section is re-written at schema 3); PR 2's route fixture (§12) carries a planet, a moon and a station `false` and a city
`true`. Refusal 11 reads it (§6.1), and so does PR 3's eligibility (§18). This amends WP-F3 §2 and
`docs/pu/simulation-pack.md` (§15).

### 3.2 The scenario verifier (PR 1; review r5, finding 3)

F10's `scviewer scenario-verify` (`scenario_verify.rs`) requires each vehicle pack to hold **exactly** the `vehicle`
and `flight` sections under its resolved record name, and the prep commandlet runs it on the candidate record before
publishing it. With the writer change alone, every re-prep of §3 would fail there. PR 1 therefore amends the verifier
and F10's contract (`WP-F10-scenario.md` §4, "each input's exact contents") together with the writer: a vehicle pack
holds exactly the `vehicle`, `flight` and `quantum` sections, all three under the resolved record name (the sorted
`(kind, id)` list equals `[(vehicle, r), (flight, r), (quantum, r)]`). Tests in `scenario_verify_tests.rs`: a vehicle
pack without its quantum section, one whose quantum section carries another id, and one with two quantum sections are
each refused with the message naming the pack and the sections found; the three re-prepped scenarios pass it.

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
| `sample` | the last stage-3q calibration sample, recorded for publication (review r2, finding 5): `requirement u64`, `cos_ppm i32`, `flags u32` (bit 0 the delay elapsed, bit 1 inside an obstruction sphere, bit 2 **unavailable**: a carry the sample needs failed, review r3, finding 8; then `requirement = 0` and `cos_ppm = 0`); taken at every stage 3q of a ship with a target in Idle, Spooling or Spooled; all zero whenever `target = 0` |
| `leg` | Transit only: the route, its plan, its cut (§6) and the departure's inputs (origin frame, position and orientation; §8.2) |

There is **no latched "calibrated" flag** (review r1, finding 6): whether the drive is calibrated is decided from the
current progress and the current requirement whenever it matters (§5.2, §7.1). The `sample` never decides anything:
Engage and stage 3q compute their own values; it exists so that a publication, including the first after a restore,
shows what the last stage 3q saw, although the model may have moved or turned the ship since. So the publication can
disagree with the next Engage's outcome (a stored requirement above the one Engage computes shows an uncalibrated ship
that then departs): it is a function of stored state by design, and restore range-checks the sample rather than
deriving it (review r11, finding 4, declined under §8.2's policy: well-formed and closed under stepping; the next
stage 3q replaces the sample). A created ship starts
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
1–6, a non-zero destination with another action, a non-zero tail, and **a non-zero header `frame` or `frame_epoch`**
(review r7, finding 9: the order is fenced by its pilot tuple, as `UC_PILOT` and `UC_DEMAND` are, and F4's admission
already refuses those header words on them, `host.rs` `admission_code`; `UC_QUANTUM` joins that rule). The same
admission code validates a restored checkpoint's pending commands, so a pending `UC_QUANTUM` with either word non-zero
is refused on restore. Tests: each word non-zero on its own, at submission (`UC_BAD_COMMAND`) and in a checkpoint's
pending queue (refused), beside the all-zero order admitted and restored. Every precondition is checked at execution, in
log order (F1), against the state the previous command left: a refused order is terminal `DENIED` with its refusal
code in the receipt (§4.4, §8.1); an applied one is `APPLIED` with result 0. **Before any quantum check** (review r3,
finding 13) the subject is looked up as for every command: an id never created, or one that names a body rather than
a ship, is the generic `DENIED` with result 0 (F1's contract, unchanged); a destroyed or older incarnation is `STALE`
with result 0. A tagged result therefore always means the subject was a live ship and the named quantum check failed.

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
| Spooled | Engage, every check of §4.4 passing | Transit | `spool = 0`, `target = 0`, `target_tick = 0`, `calibration = 0`, `sample` zero, `leg` = the route and plan, `cut = 0`, `index = 0`, the **actuation summary zero** (review r4, finding 10); the departure (§7.1); `QT_DEPARTED` |
| Transit, `cut = 0`, `index < h + c` | Abort | Transit, or Cooldown when the cut leaves no tick (`N_eff = index`, only `index = 0`) | `cut = index + 1`; `QT_ABORTED`; when `N_eff = index` the drop-out below at once, in stage 1, and the ship is **settled** for the rest of the tick (§6.6, §7.3) |
| Transit, not cut | stage 6 of the tick on which `index` reaches `N`, the arrival committing | Cooldown | `leg` cleared, `cooldown_end = k + T_cool`; `QT_ARRIVED` |
| Transit, not cut | the same, the arrival refused | Cooldown | `leg` cleared, `cooldown_end = k + T_cool`; `QT_DROPPED` (§7.2) |
| Transit, cut | stage 6 of the tick on which `index` reaches `N_eff` (or stage 1 when the Abort leaves `N_eff = index`) | Cooldown | `leg` cleared, `cooldown_end = k + T_abort`; `QT_DROPPED` |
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
| 11 | `UNSUPPORTED_DESTINATION` | a **surface destination**: its world-schema-3 `on_parent_surface` is true (Lorville; review r3, finding 10; review r4, finding 1: a moon is a body destination and is not refused), from any route frame; or the marker is not fixed in the route frame (§6.1). PR 3 lifts it for surface destinations |
| 12 | `OBSTRUCTED` | the straight path passes within an obstruction sphere (§6.2) |
| 13 | `ROUTE_BOUNDS` | a route or plan quantity leaves §9's engage-time bounds |
| 14 | `REFRAME` | the departure reframe is refused (any denial F4's reframe can give: the admitted range, the link check, the angular rate, the depth limit, an exhausted epoch) |
| 15 | `NOT_IN_TRANSIT` | Abort outside Transit |
| 16 | `BRAKING` | Abort when `index ≥ h + c`: the next tick is a braking tick (review r4, finding 11: a cruise is never refused) |
| 17 | `WRONG_SPOOL_STATE` | Spool outside Idle; Unspool outside Spooling and Spooled |
| 18 | `NOT_ALIGNED` | Engage while the **current** angle to the target exceeds the process limit (`cos_ppm < c_process`, §5.2) |
| 19 | `ALREADY_ABORTED` | Abort when the leg already has a cut (review r2, finding 1) |
| 20 | `UNREACHABLE` | a carry Engage needs fails: the ship or the marker up to the route frame (the angle and the requirement; review r16, finding 1) or the ship up to its nearest body (code 7's test), a position the positions-only walk (§5.2) finds outside F4's admitted range (review r3, finding 8) |
| 21 | `BEYOND_RANGE` | the marker is farther from the ship than the drive's `jumpRange` (review r3, finding 15; the client would jump partway, §6.1) |

**Checks per action, in this order; the first that fails is the receipt's code:**
- Spool, Unspool: 5, 4, 17. Target: 5, 4, 6. ClearTarget: 5, 4.
- Engage: 5, 4, 1, 2, 11 (its surface test: the destination's world-schema-3 `on_parent_surface`, §3.1; review r5,
  finding 8), 20, 3, 18, 9, 8, 7, 11 (its fixed-marker test), 14,
  10, 21, 13, 12. Codes 20, 3 and 18 are evaluated at stage 1 from the pose the previous command left, at
  `q(k − 1)`, with §5.2's arithmetic (review r1, finding 6). Code 14 computes the departure reframe without
  committing it; 10, 21, 13 and 12 use its result (§7.1).
- Abort: 15, 19, 16. A second Abort in the same batch as an `index = 0` Abort finds the ship in Cooldown (15); a
  second Abort in the same batch as a first Abort at `index > 0` finds the cut (19); **on the next tick** it finds the cut
  (19) while braking continues, that is when `N_eff > i + 1`, and finds Cooldown (15) when `N_eff = i + 1`: then the
  Abort tick's stage 4q made the only braking move and stage 6 dropped the ship out in that same tick (review r8,
  finding 3: `i = 1` with `N_eff = 2i`, and any cruise Abort on a leg with `h = 1`, `N_eff = i + h`). A cut leg has no
  ramp or cruise tick after its cut: its next move is braking.
- **Before every one of these, F1's lookup and fence** (review r4, finding 9): each command first meets its own
  preconditions as F1 defines them, then the quantum rules. A `UC_THRUST`, `UC_REFRAME` or `UC_DESTROY` fenced with
  the ship's membership epoch from before a departure in the same batch is `STALE` (the departure reframe moved the
  epoch); with the current fence, Thrust and Reframe are `DENIED` (Transit or settled), and Destroy follows F1's own
  rule (a ship carrying another entity in its frame is `DENIED`; an empty one is destroyed, its leg with it).

**States one batch can reach, and what later commands of the batch find** (review r3, sweep). Commands execute in log
order against the state the previous one left, so every outcome below is by the rules above, not by exception:
Spool then Engage (Spooling: 1); Target then Engage (progress 0: 3); Engage then Thrust or Reframe (Transit:
`DENIED`); Engage then any order but Abort (5); Engage then Abort (`index = 0`: settled drop-out) then Thrust, Reframe
(settled: `DENIED`) or any quantum order (Cooldown: 4, Abort 15); Engage then Destroy (the leg goes with the
incarnation; a Create of the same id in the batch starts Idle, not settled, and is stepped normally). A pilot handoff
during a leg (`UC_PILOT` with a new epoch) leaves the leg running: the new pilot's Abort applies, the old pilot's is
`STALE`. In a bound session the host admits only its configured actor: it refuses a `UC_QUANTUM` naming another actor
at admission (`UC_BAD_COMMAND`, F4's rule for demands, `host.rs`), so a handoff between **distinct** actors is a
property of the rules, observed in an unbound replay, while a bound session observes its own actor releasing and
reacquiring the seat under a new epoch (review r8, finding 6).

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
  `0 ≤ θ_p ≤ θ_w ≤ 90°`, so the requirement is never 0 and `c_warning ≥ 0` (review r1, finding 6), and that **every
  tick inside the process angle advances**: `round_half_away(rate_ppm × c_process ÷ (60 × 10⁶)) ≥ 1` (review r3,
  finding 9: a positive record rate of 0.00001 gives `rate_ppm` 10 and would add 0 every tick for ever). Since the step
  grows with `cos_ppm`, the weakest in-band tick is at `c_process`; a drive below this is refused at session creation
  (so `θ_p = 90°`, where `c_process = 0`, is refused too). Golem: `rate_ppm` 1,000,000,000; `min_ppm` 5,000,000,000;
  `c_process` 996,195; `c_warning` 990,268; its weakest step 16,603,250.
- **During spooling** (Sourced default, review r3, finding 15): progress runs in Spooling as well as Spooled, as the
  client's `v_qdrive.calibrate_after_spool` registered value 0 makes it (§2.4). This choice decides the route's
  timeline: the Golem calibrates over ticks 91–390 while it spools until 318, and departs at 391; with calibration only
  after the spool it would calibrate over 319–618 and depart at 619. The corpus case `quantum-leg` gates it.
- **Delay (Declared):** progress starts `delay_ticks = round_half_away(calibration_delay_us × 60 ÷ 10⁶)` ticks after
  the target was selected: in tick `k` only when `k − target_tick ≥ delay_ticks` (a difference, never a sum, so a
  Target near the last representable tick cannot overflow; `k ≥ target_tick` always; review r2, finding 7). The
  field's name says "delay"; where the client applies it was not traced. Golem: 90 ticks.
- **When it runs** (Sourced conditions, §2.4): state Spooling or Spooled, a target, the delay elapsed, and the ship not
  strictly inside its nearest body ancestor's obstruction sphere (refusal 7's test). In Cooldown it does not run
  (**Declared**: the client allows it there, but our cooldown has no spool, which the client also requires).
- **The positions-only walk** (review r13, finding 1). Every "positions only" carry in this brief (the ship and the
  marker up to the route frame here, the ship up to its nearest body for refusal 7, the marker and the obstruction centres into
  `F`, §6.1–6.2, and their re-runs on restore) is F3's walk of a point: `Link::up_position` up to the common ancestor,
  **with `position::in_range` applied after each upward link** (as F3's walk does, `world.rs`; `up_position` itself
  checks only the `i128` arithmetic; review r14, finding 4), then `Link::down_candidate` down (which checks the range
  of each result itself); it refuses only a position outside F4's admitted range, at **any** link. It is **not**
  `World::carry_position`, which builds a `Motion` and runs F4's full `carry`, whose rotating-link check bounds
  `Ω × r` and would refuse a point that fits: a **ship** 10¹² m off the spin axis in a spinning planet's frame has a
  rate–offset product above 2⁹², yet its position walked up fits, so its sample is available, and only its full
  departure reframe refuses it (14; §12; review r18, finding 2: a distant marker in the parent frame crosses no
  spinning link on its walk up, so it cannot show this). Only
  the departure and arrival reframes, which carry motion, use F4's full carry.
- **The geometry is the route's** (review r16, finding 1). Calibration and Engage measure in the **route frame** `F`
  that the departure would use (§6.1: the lowest common ancestor of the ship's frame and the destination's frame),
  never in the ship's own frame: both the ship's position `p_F` and the marker `M` are walked **up** to `F` (the
  positions-only walk, the stage-1 snapshot, `q(k − 1)` for spinning links, F5 §2.4), and the ship's orientation is
  composed up the same links exactly as the departure reframe composes it (F4 row 9), giving its forward axis in `F`.
  So the sampled direction and distance are those of the leg Engage would plan (`w = M − p_F = −d`), with no
  transposed rotation anywhere: F4's quantised rotation and its transpose are only approximate inverses, and carrying
  the marker **down** into the ship's frame let a ship face away from its route (Astra's witness: a static child frame
  at zero translation with quaternion `(0, 0, 480191942, 960383884)`, the route-frame marker at `(6 × 10¹¹, 8 × 10¹¹, 0)`
  m, the ship 1 m along local +X from the carried marker and facing local −X: the down-carried sample read
  `cos_ppm` = 1,000,000, while after the departure carry the marker is about 744.058 m **behind** the ship). The
  per-link availability checks are unchanged (each upward link's range filter; a failure is an unavailable sample).
- **The angle** `cos_ppm`. `w = M − p_F` in s-units, in `F`; `w′ = w >> σ_w` with
  `σ_w = max(0, bitlen(max |wᵢ|) − 60)` (arithmetic shift); `f` the first column of the quantised matrix of the ship's
  orientation composed up to `F` (row 5): body +X, the forward axis, in `F`. Then
  `cos_ppm = clamp(round_half_away(10⁶ (f · w′) ÷ (2³⁰ ⌊√(Σ w′ᵢ²)⌋)), −10⁶, 10⁶)` (row F6-12), and 0 when `w′ = 0`.
  The clamp matters only for a marker a few s-units away (the floor root of a tiny `|w′|` can be well below it), where
  Engage is refused anyway (10). Since the arrival point lies on the segment from the ship to the marker (§6.1), the
  direction to the marker is the direction to the arrival point.
- **The requirement** (row F6-13; binary64 up to the rounded increment, then an integer sum; review r12, finding 1:
  adding `min_ppm` in binary64 before rounding gives a different value, e.g. `min` = 1,000,000,000, `max` =
  1,000,000,064 units, `jumpRange` = 64,000,000 m and an axial marker 0.49 m away: the increment is 0.49 ppm, so the
  integer sum gives 10¹⁵ ppm, while `10¹⁵ + 0.49` in binary64 is `10¹⁵ + 0.5` and rounds to `10¹⁵ + 1`; execution,
  restore and the oracle all use the integer sum, and this witness joins the cross-target gate): `distance_m = (⌊√(Σ w′ᵢ²)⌋ · 2^σ_w) ÷ 3_600_000_000.0` (one division by that binary64 constant; review r4, finding 12); `ratio =
  min(max(distance_m ÷ jump_range, 0), 1)` with `jump_range` the f32 widened; `requirement = min_ppm +
  round_half_away((max_ppm − min_ppm) × ratio)`, in `[min_ppm, max_ppm]`. For the route drives (`jumpRange` just below
  the f32 maximum, the Golem's bits `0x7f7ffffd`) it is `min_ppm`, as for the synthetic `f32::MAX` witness.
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
- **A failed carry** (review r3, finding 8). Walking the ship or the marker up to the route frame, or the ship up to its
  nearest body, can be refused at the admitted range's extremes (a targeted ship carried far out in another ship's
  frame). Then the tick's sample is **unavailable**: `requirement = 0`, `cos_ppm = 0`, flags bit 2 set (the delay bit
  still recorded, bit 1 clear); progress is **unchanged** (neither advanced nor reset, and no event), as in the stall
  band; and Engage is refused with 20. The next tick tries again.
- **At Engage** (codes 20, 3 and 18): the carries, the requirement and `cos_ppm` are recomputed at stage 1 from the
  pose the previous command left; Engage needs the carries to succeed, `calibration ≥ requirement` and
  `cos_ppm ≥ c_process` **now**. A ship that drifted into
  the warning band after calibrating keeps its progress (the client's stall) but cannot depart until it is aligned
  again; a ship that flew far enough to raise the requirement must calibrate the difference.
- Golem, aligned exactly: 16,666,667 per tick, 300 ticks (5 s); at 5° off-axis 16,603,250 per tick, 302 ticks.

### 5.3 Cooldown

- After a leg that was not cut (arrival or refused arrival): `T_cool = max(1, round_half_away(cooldown_us × 60 ÷
  10⁶))` (row F6-10). Golem: 864 ticks.
- After a cut leg: the client's abort scaling (§2.4) **with its clamp** (review r5, finding 2),
  `T_abort = max(1, round_half_away(cooldown_us × 60 × min(u_abort, D_v) ÷ (10⁶ × D_v)))` (row F6-14). `u_abort` is
  the displacement of the last tick moved before the Abort order (§6.6), and `v₀` for an Abort at `index = 0`; `D_v`
  is the drive speed in v-units. The clamp is the client's `clamp(speed ÷ driveSpeed, 0, 1)`, applied before rounding,
  and it is needed: the scaled law's middle move may exceed its law by one v-unit (§6.4), so `u_abort` can be `D_v + 1`.
  (Review r5's flat drive: `D = E` = 1 mm/s, `A₁ = A₂` = 1 mm/s², `v₀ = 0`, `L` = 3,959,999 s-units gives `h` = 61,
  `c` = 3, `N` = 125 and `d(63)` = 60,001 against `D_v` = 60,000; an Abort at 63 is legal, and a 3,600 s cooldown
  would give 216,004 ticks against `T_cool` = 216,000 without the clamp.) With it, `min(u_abort, D_v) ÷ D_v ≤ 1` and
  rounding half away is monotone, so **`T_abort ≤ T_cool`** for every cut, and §9's `T_max` is `T_cool`.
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
- **Surface destinations are PR 3's** (refusal 11; review r3, finding 10). From inside Hurston's frame the route frame
  is Hurston itself and Lorville's marker is fixed in it, and a straight leg from 1,050 km above the city could end
  about 1,020.85 km from the centre, clear of the 1,008.9 km obstruction sphere. So the fixed-marker test alone would
  let PR 2 fly the leg reserved for owner question 1. Round 3's frame-tree rule ("a frame strictly below a body
  frame") would also refuse a moon, a body below its planet (review r4, finding 1). So the rule reads the destination's
  own map type: **a destination whose world-schema-3 `on_parent_surface` is true is a surface destination** (§3.1),
  refused by PR 2 from any route frame. It is data (the client's own `StarMapObjectType` field), not a name, and it
  keeps PR 2 the same under either answer to the owner question. Lorville (`LandingZone`, on its parent's surface) is
  refused; Hurston, Green Glade and a moon (not on a surface) are not.
- **The start** `S` is the ship's position carried into `F` (the departure reframe's result, §7.1).
- **The radius test, exact** (refusal 10). `d = S − M` and `R = 3,600 r` in s-units (`r` the arrival radius in µm,
  `1 ≤ r ≤ 2⁵⁰`, so `R < 2⁶²`). Refused when `Σ dᵢ² ≤ R²`, computed exactly in 256-bit integers. This test runs **before** §9's
  coordinate check (13), so its bound comes from F4's position lattice, not from §9 (review r6, finding 6): `S` and
  `M` are admitted positions in `F` (each axis in `[MIN, MAX]`, `position.rs`), so `|dᵢ| ≤ MAX − MIN < 2⁸⁶` and the sum
  is below `3 · 2¹⁷² < 2¹⁷⁴`. No coordinate is rounded before this test.
- **The drive's range** (refusal 21; review r3, finding 15; **Declared** divergence). The client caps a target beyond
  `jumpRange` and jumps partway (§2.4); F6 refuses instead, so every leg ends at its destination's arrival point and the
  arrival contract (§7.2) has one meaning. **The predicate is exact in s-units** (review r5, finding 9: round 4 rounded
  `d` to whole micrometres first, so a marker one s-unit beyond an exactly representable range rounded back onto it
  and passed). Once per asset, from the f32 bits `jumpRange = m · 2^e` (`m` the integer significand, `e` its
  exponent): `n = m × 3,600,000,000` (the range in s-units is `n · 2^e`, `n < 2⁵⁶`) and
  `range2_s = ⌊(n · 2^e)²⌋`, exactly: `n² << 2e` for `e ≥ 0`, `n² >> (−2e)` for `e < 0`; **unbounded** (never refuses)
  when `n · 2^e ≥ 2⁸⁷`, which exceeds every `|d|` two admitted F4 positions can have (`|d| < √3 · 2⁸⁶ < 2⁸⁷`; review r6,
  finding 6: round 5's `2⁷⁶` sentinel relied on §9's coordinate check, which runs **after** 21, so a `jumpRange` of
  2⁴⁵ m, about 2⁷⁶·⁷ s-units, was treated as unbounded and a marker 2⁴⁶ m away reached 13 instead of 21); so
  `range2_s < 2¹⁷⁴`. Refused when
  `Σ dᵢ² > range2_s`, in 256 bits. Since `Σ dᵢ²` is an integer, this is exactly `|d| > jumpRange` in real numbers.
  The route drives' range is just below the f32 maximum (unbounded here), so it never refuses them. Tests (review r4,
  finding 12; review r5, finding 9): a synthetic 1,000 km drive (the f32 1,000,000 exactly: `m` = 16,000,000, `e` = −4,
  `range2_s` = (3.6 × 10¹⁵)²) is refused from Green Glade toward Hurston (1,289,045 km), refused 1,001 km from a
  station destination's marker (arrival radius 24 km) and admitted 999 km from it; and on an axis through that marker,
  admitted at `|d|` = 3.6 × 10¹⁵ − 1 and 3.6 × 10¹⁵ s-units and refused at 3.6 × 10¹⁵ + 1 (round 4's rounding admitted
  it; the ±1 s-unit ships start from a restored state, §12 "Placement", since `UC_CREATE` places whole millimetres);
  and **an input beyond both limits** (review r6, finding 6): `jumpRange` = 2⁴⁵ m and a marker 2⁴⁶ m from the ship, so
  its coordinates also exceed §9's 2⁶¹ µm, is refused **21**, by the precedence of §4.4.
- **The arrival point** `A` (Sourced line, Declared lateral offset 0; row F6-6). It is formed after 10 and 21 and before
  §9's coordinate check (13), so it is defined for every `|dᵢ| < 2⁸⁶`: the shift brings `d′` below 2⁶² whatever `d` is,
  and `|A − M| ≤ R + ε_A` (the exact point is at `R`; review r8, finding 7: `|A − M| ≤ R` is false, since `R` = 3,600 and
  `d` = (3,600, 1, 0) give `ρ` = 3,600 and `A − M = d`, `|A − M|² = R² + 1`) keeps `A` in `i128` for 13 to check:
  - `σ = max(0, bitlen(max |dᵢ|) − 62)` and `d′ = d >> σ` (arithmetic shift, so **`|d′ᵢ| ≤ 2⁶²`**, attained:
    `−(2⁶³ − 1) >> 1 = −2⁶²`; review r8, finding 7), and
    `max |d′ᵢ| ≥ 2⁶¹` when `σ > 0`);
  - `ρ = ⌊√(Σ d′ᵢ²)⌋` (the sum **at most** 3 · 2¹²⁴, attained by three such components, in `u128`);
  - `Aᵢ = Mᵢ + round_half_away(R · d′ᵢ ÷ ρ)` (the product below 2¹²⁴).
- **Its error, bounded.** Let `A* = M + R d ÷ |d|`, the exact point. With `d′ = d ÷ 2^σ − f`, `0 ≤ fᵢ < 1`:
  `|A − A*| ≤ R ÷ ρ + 2√3 R ÷ |d ÷ 2^σ| + √3 ÷ 2` s-units (the floor square root, the shift's change of direction, the
  three roundings). When `σ = 0` the shift term is 0 and `R < |d|`, `ρ ≥ |d| − 1`, `|d| > R ≥ 3,600`, so
  `|A − A*| < 1.0003 + 0.867 < 1.87` s-units. When `σ > 0`, `|d ÷ 2^σ| ≥ 2⁶¹` and `ρ ≥ 2⁶¹ − 1`, so
  `|A − A*| < 2.000001 + 6.93 + 0.867 < 9.8` s-units. **`ε_A = 10` s-units (2.8 nm)** bounds every case; the tests
  compare with a 256-bit rational oracle.
- **The route vector** `Δ = A − S` (exact). **The route length** `L = ⌊√(Σ (Δᵢ >> τ)²)⌋ · 2^τ`,
  `τ = max(0, bitlen(max |Δᵢ|) − 62)` (so `|Δᵢ >> τ| ≤ 2⁶²` and the sum of squares is at most 3 · 2¹²⁴, both
  attainable, in `u128`). `L` is the denominator of progress: the arrival is exact whatever `L` is, and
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
- **the segment test** is skipped when `S` lies inside it: the client checks for obstacles ahead, and a ship leaving a
  station's sphere must be able to jump (Green Glade's exterior pad lies inside its 8 km sphere); otherwise refusal 12
  when the closed segment `[S, A]` comes strictly closer than `r_o` to `C_o`;
- **the endpoint test** is never skipped (review r8, finding 4): refusal 12 when `A` lies strictly inside any sphere,
  `|C_o − A|² < r_o²`, also when that sphere contains `S`. Without it a body destination whose marker is off its
  origin could end inside its own obstruction sphere from a start inside it: a static body with its marker at +20 km,
  arrival 100 km and obstruction 90 km, approached from −85 km in a sibling station frame (no body ancestor, so no
  refusal 7), gives `A` at −80 km, inside the 90 km sphere about the origin. The departure exception is unchanged: a
  leg leaving a station's sphere ends far outside it (on the route, `A` is 1,050 km from Hurston, beyond its
  1,008.9 km).
- **Both tests are of the departure snapshot** (review r9, finding 6): every centre is carried into `F` at
  `q(k₀ − 1)`, and clearance is guaranteed there only. A sphere that moves in `F` during the leg (a moon off its
  planet's spin axis, carried by the spin) can cover `A` by the arrival tick. The arrival does **not** re-test
  obstruction (**Declared**: the client raycasts once, before departure; a drop-out at `q(k)` would leave the ship at the
  same point, in `F` instead of its frame, and help nothing): the leg arrives, by §7.2's rules, into the frame that
  contains `A` (the moon's, when `A` is inside its grid), inside that moon's obstruction sphere, with one `QT_ARRIVED`;
  while it stays inside, its next Engage is refused **4** during its cooldown and **3** after it (it can spool and
  target there, but calibration does not run inside an obstruction sphere, §5.2, so progress stays 0 and 3 precedes 7
  in §4.4's order; review r11, finding 6). The moving-moon test (§12) asserts exactly that sequence. Refusal 7 itself
  needs a ship that calibrated **outside** a sphere and then moved inside it before Engage; a separate test supplies
  that ship.

**Spheres farther than their radius from the segment's bounding box are discarded first** (§9; review r15, finding 1;
review r17, finding 1: the true point-to-box distance, `Σ gᵢ² > r²`), on the same rounded points; the tests below run
on the rest.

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

### 6.4 The plan: the client's envelope on the tick lattice, scaled to the route

The motion lattice is exact under integer acceleration: a per-tick displacement `u` (s-units) is a velocity of `u`
v-units. The plan takes the client's envelope with its breakpoints on whole ticks, picks the **shortest whole-tick leg
of that law that covers the route**, and **scales its distances down to the route's length** (review r3, finding 4:
round 2's plateau could drop to 0.561 of the ramp's speed for two ticks; the scaled law has no plateau of its own and no
such step):
- **Units.** `D_v = 60,000 · D_mm`, `E_v = 60,000 · E_mm` (v-units); `a₁ = 1,000 · A₁_mm`, `a₂ = 1,000 · A₂_mm`
  (µm/s², v-units per tick); `v₀` as §6.3.
- **Speeds in closed form** (review r2, finding 3). The ramp is defined by its speeds `v(i)`, `i = 0 … top`,
  `top = n₁ + n₂`, each computed from `i` alone; its accelerations are their differences `a(i) = v(i) − v(i − 1)`.
- **Stage one** (row F6-2): `n₁ = ⌈(E_v − v₀) ÷ a₁⌉` (0 when `v₀ = E_v`); `v(i) = v₀ + i a₁` for `i < n₁` and
  `v(n₁) = E_v`. Its last acceleration is the remainder `(E_v − v₀) − (n₁ − 1) a₁`, in `(0, a₁]` by the ceiling: a
  clamp to the stage's end speed, never negative, never above `a₁`.
- **Stage two** (rows F6-3, F6-4): `n₂ = max(1, round_half_away(120 (D_mm − E_mm) ÷ (A₁_mm + A₂_mm)))`, which is
  `60 T₂` rounded. With `K = D_v − E_v`, `G(j) = 2 A₁_mm n₂ j + (A₂_mm − A₁_mm) j²` and `H = n₂² (A₁_mm + A₂_mm)`:

  ```
  v(n₁ + j) = E_v + round_half_away( K · G(j) ÷ H ),   j = 0 … n₂
  ```

  `K G(j) ÷ H` is the exact speed of the client's linearly changing acceleration from `A₁` to `A₂`, scaled so that the
  ramp spans exactly `n₂` ticks. Rounding the cumulative speed, never the per-tick increment, gives the exact endpoint
  (`G(n₂) = H`, so `v(top) = D_v`), non-negative accelerations for every admitted profile including a falling one
  (`G` increases on `[0, n₂]`: its increment `2 A₁ n₂ + (A₂ − A₁)(2j − 1)` is linear in `j`, so on `j = 1 … n₂` it is at least the smaller of its
  ends, `(2n₂ − 1) A₁ + A₂` at `j = 1` and `A₁ + (2n₂ − 1) A₂` at `j = n₂`, that is
  `≥ (2n₂ − 1) min(A₁, A₂) + max(A₁, A₂) > 0` for a rising and a falling profile alike (review r11, finding 8: round 3
  printed the falling profile's end for both), and rounding half
  away is monotone), and each acceleration within one v-unit of the exact mean over its tick. `D = E` is admitted: then
  `K = 0`, `n₂ = 1` and stage two is one tick at `D_v`. The product `K G(j)` reaches 2¹³⁶ and is formed and divided in
  256 bits (§11).
- **The ramp's distance** `P(i) = Σ_{1 ≤ t ≤ i} v(t)`: the moves only; `v(0) = v₀` is the speed before the first move,
  not a move (so `T = 2 P(h) + c D_v = Wc(N)`; Appendix B's moving departure has `T` = 2 `v(1)`).
- **The law's leg** `W` (row F6-5): the shortest whole-tick leg of the law that reaches `L`:
  - **ramp case**, `2 P(top) ≥ L`: `h` = the smallest `i ≥ 1` with `2 P(i) ≥ L`, `c = 0`;
  - **cruise case**, `2 P(top) < L`: `h = top`, `c = ⌈(L − 2 P(top)) ÷ D_v⌉ ≥ 1` (in `u128`, bounded by §9 before
    narrowing);
  - `N = 2h + c` ticks, `W(n) = v(n)` for `n ≤ h`, `D_v` for `h < n ≤ h + c`, `v(N + 1 − n)` for `n > h + c`; its
    cumulative sum `Wc(n)`, symmetric (`Wc(N − n) = T − Wc(n)`), and its total `T = Wc(N) = 2 P(h) + c D_v ≥ L`.
- **The scale** `κ = L ÷ T ∈ (0, 1]`. Since `2 P(h − 1) < L` (ramp) or `c` is the least cruise covering `L`,
  `T − L < 2 v(h)` (ramp) or `T − L < D_v` (cruise): on the route `κ` = 0.998285 (Golem, fixture), 0.997292
  (Gladius), 0.999767 (C2); only short routes are scaled much (30 km: 0.871; the shortest sweep routes: 0.17).
- **Positions** (row F6-5), exact integers in route s-units:

  ```
  Z(n) = ⌊L · Wc(n) ÷ T⌋              for 2n ≤ N
  Z(n) = L − ⌊L · (T − Wc(n)) ÷ T⌋    for 2n > N
  ```

  `Z(0) = 0`, `Z(N) = L`; each `Z` is one 256-bit multiply and floor division (§11). The tick's displacement is
  `d(n) = Z(n) − Z(n − 1)`.
- **What the scaled law guarantees** (each checked by the oracle):
  - **the error of a move** (review r4, finding 4), `e(n) = d(n) − κ W(n)`: for every **interior** move (all but the
    middle one) `−1 < e(n) < 1`, because both of its positions are floors of the exact scaled positions on the same
    side of the middle; the **middle move** (`n = (N + 1) ÷ 2` when `N` is odd, `n = N ÷ 2 + 1` when it is even) spans
    the two halves' roundings, and `0 ≤ e(n) < 2`;
  - **never faster than the law**: `0 ≤ d(n) ≤ W(n)` for interior moves (`κ ≤ 1` and `e < 1`), and `≤ W(n) + 1` for
    the middle move;
  - **its acceleration error**, `(d(n) − d(n − 1)) − κ (W(n) − W(n − 1))`, lies in `(−2, 2)` between two interior
    moves and in `(−3, 3)` where the middle move is one of the two (round 3 claimed one v-unit; Astra found
    +1.934852422 at the fixture's tick 388, and the bounds above are what the floors give). Measured: the fixture's
    interior maximum 1.934852, its middle 1.512207; 600 random legs 1.910914 and 2.166667. A flat stretch of the law
    (the cruise, or `D = E`) jitters accordingly (`D = E` = 1 mm/s, `v₀ = E`, `L` = 1,080,002 s-units: moves of
    56,842 to 56,844). There is no plateau below the ramp's end speed (round 2's 0.561 `U` step is gone: on the fixture
    the two central moves are equal);
  - **exactly symmetric**: `d(N + 1 − n) = d(n)` for every `n`, except when `N` is even and `L` odd, where the central
    pair differs by one v-unit;
  - **the exit speed** is `v₀`, the mirror of `v(0)` (the exit velocity, §7.2, uses `v₀` unscaled);
  - **its peak** is the largest `d(n)` it emits (the central tick or the cruise), at most `W_max + 1` with
    `W_max = v(h)` (ramp) or `D_v` (cruise) (review r3, finding 5: no closed form stands in for an emitted value).
- **Index arithmetic** (review r4, finding 5). `N` may be `2³² − 1`, so every expression on tick numbers (`2n ≤ N`,
  `N + 1 − n`, `index < h + c`, `2 · index`, the mirrored tick of a braking move, `N_eff`) is evaluated in `u64`
  (all its operands are below 2³³), in stepping, publication and restore alike; `N + 1 − n` is formed as
  `(N − n) + 1` with `n ≤ N`. Only `index`, `cut`, `h` and `c` are stored as `u32`.
- **Computing it.** At the Engage order, by one pass over at most `top ≤ 2¹⁶` ramp ticks (§9); the cruise in closed
  form. Stored as `(n₁, n₂, h, c, T)`. During the leg the state keeps `w = Wc(index)`, the law's distance done; each
  tick adds `W(index + 1)` (a closed-form speed) and forms `Z`, so each tick is O(1) and nothing is enumerated.
- **Residuals are never left to one tick** (review r2, sweep): stage one's last acceleration is a bounded clamp in
  `(0, a₁]`; stage two rounds cumulative speeds; the scaling floors cumulative positions; progress (§6.5) carries its
  remainder exactly per axis, and the arrival lands on `A` by the invariant, not by a correction.

**Against the client's continuous law** (Appendix B; recomputed for revision r4 by a fourth independent implementation
of these rules that emits every position and checks `Z(N) = L`, the non-negative displacements, the law bound, the
symmetry with its one exception and the abort mirror, and integrates the client's three branches, with `D = E` as a
zero-duration stage two; the PR's oracle recomputes them again):

| Leg | Plan `N` (ticks, s) | Client total | Plan peak (emitted) | Client peak |
|---|---|---|---|---|
| Golem, Green Glade pivot → Hurston arrival point (1,287,994.655 km), from rest | 1,158 (19.300 s) | 19.271 s | 150,878,949 m/s | 151,145,167 m/s |
| Gladius, same | 1,178 (19.633 s) | 19.596 s | 150,845,961 m/s | 151,172,081 m/s |
| C2 (Kama: `E` = 190,000 km/s, stage one alone exceeds half the route), same | 2,086 (34.767 s) | 34.779 s | 74,022,681 m/s | 74,066,803 m/s |
| Golem, 10 Gm (full ramp, 2,083 cruise ticks) | 3,599 (59.983 s) | 59.964 s | 219,176,398 m/s | 219,200,000 m/s |
| Golem, 30 km | 8 (0.133 s) | 0.108 s | 448,967 m/s | 555,539 m/s |
| Review r2's falling profile (`A₂ < A₁`), 500 km | 371,108 (6,185.133 s) | 6,185.138 s | 83.334 m/s | 83.334 m/s |
| Review r3's moving departure (`E` = 60,000, `D` = 60,001 mm/s, `A₁ = A₂` = 1,000 mm/s², `v₀ = E`), 1.5 m | 2 (0.033 s) | 0.025 s | 45.0 m/s | 60.0 m/s |

**`a_max`** is the largest ramp acceleration next to the leg's turn that exists:
`a_max = max{ a(i) : i ∈ {h − 1, h, h + 1}, 1 ≤ i ≤ top }` (never empty, `n₂ ≥ 1`).

**The bounds, measured, gated and scoped** (review r3, finding 5). Over 3,000 routes (log-uniform from **1 km to
40 Gm**, the **three route drives**, `v₀` from 0 to min(`E`, 300 m/s)), the plan's duration minus the client's lies in
**[−1.00, +3.14] ticks**, and its peak differs from the client's by at most **1.82 `a_max`**. The PR gates on
**[−2, +4] ticks** and **3 `a_max`** in exactly that domain, and reports the extremes. Outside it (sub-kilometre
routes, other profiles, departures near `E`) the comparison is reported, not gated: a leg of a few ticks is dominated
by the lattice (the 1.5 m moving departure runs at 45 m/s for two ticks where the client's law cruises at 60 m/s for
1.5 ticks). The sources of the difference are the lattice's: the leg is whole ticks, at least two; stage one fills at
least a tick; the semi-implicit lattice moves a tick's end speed; and the scale `κ` lowers the whole profile by
`T − L < 2 v(h)` over `T`.

### 6.5 Progress along the route

The leg holds `index` (ticks moved, `0 … N_eff`), `w` (the law's distance done in the forward sense), after a cut `wb`
(the law's distance still to unwind, §6.6), and a remainder `rem` per axis, 0 at departure. `travelled`, the route
distance moved, is a function of them (`Z(index)` without a cut; §6.6 with one). A tick of the leg (stage 4q, §7.3):
1. its displacement `u = d(index + 1)` from the effective plan (§6.6);
2. for each axis (row F6-7): `t = Δᵢ u + remᵢ`; `posᵢ += ⌊t ÷ L⌋`; `remᵢ = t mod L` (Euclidean);
3. `velᵢ = round_half_away(Δᵢ u ÷ L)` (row F6-8): the velocity along the line, within one v-unit of the tick's
   actual change of `posᵢ` (**Declared**: it is not the exact position change, so that it can be validated on restore
   without the previous position); orientation held, angular velocity 0; `index += 1`.

**Invariant:** `posᵢ = Sᵢ + ⌊Δᵢ · travelled ÷ L⌋` and `remᵢ = Δᵢ · travelled − L (posᵢ − Sᵢ)`. At `travelled = L`
the position is exactly `A`. Overflow: `max |Δᵢ| · (W_max + 1) ≤ 2¹²⁶` is an engage-time bound (§9, a checked
product), and `rem < L < 2⁷⁶`.

**No spatial work in transit** (review r3, finding 16). Before its last tick, a ship in Transit with no order that tick
does no environment sample (stage 2 is skipped for it, §7.3), no gravity walk, no link walk, no carry, no containment
test, no grid crossing and no interest computation, whatever the speed or the distance: only steps 1–3 above. The
work of a step is bounded by a constant for each segment (a ramp or braking tick: one closed-form speed, one 256-bit
`Z`; a cruise tick: one `Z`; the progress step), independent of `L`, `D` and the tick number. The arrival's own carry
and grid checks happen once, on the last tick (§7.2). The test counts both (§12).

### 6.6 Abort (complete and restorable)

- **Accepted** when the leg has no cut and `index < h + c`: the next tick is a ramp or cruise tick (review r4,
  finding 11: round 3's cutoff, the temporal midpoint `2 · index < N`, refused an Abort in the second half of a long
  cruise; the 10 Gm leg's cruise runs to tick 2,841, so an Abort at `index` 1,800 or 2,840 is accepted and at 2,841
  refused). Refused outside Transit (15), when a cut exists (19; a cut is never replaced, review r2, finding 1), and
  when the next tick would brake (16). An Abort in the same tick's stage 1 as its Engage has `index = 0`. **Restore
  uses this same predicate** on the saved cut, `cut − 1 < h + c` (§8.2; review r5, finding 1: round 4 kept the old
  midpoint test there, so the legal 10 Gm cut at 1,800, `cut` = 1,801, was refused on restore).
- **The cut** is recorded as `cut = i + 1`, `i = index` (0: not cut). The leg keeps its **original** plan, and its
  **effective** plan follows: the ship moves back out of its law by **mirroring what it has moved**, up to the ramp:
  - `i ≤ h`: braking mirrors the moves `d(i), d(i − 1), …, d(1)`; `N_eff = 2i`; it ends at `travelled = 2 Z(i)`;
  - `i > h` (in the cruise): braking mirrors the ramp's moves `d(h), …, d(1)`; `N_eff = i + h`; it ends at
    `travelled = Z(i) + Z(h)`;
  - either way every braking move after a cut repeats a move the leg already emitted, in reverse order: the braking
    speed follows the ramp down, **carrying the ramp's rounding jitter** (review r4, finding 4), so consecutive braking
    moves differ by `−κ` times the law's acceleration within the interior bound `(−2, 2)` (on a flat stretch a braking
    move may exceed the one before it by up to one v-unit); it is not claimed to fall strictly monotonically;
  - **a cut leg ends short of `L`**: for `i ≤ h` with `c > 0`, `Z(i) ≤ L · Wc(h) ÷ T < L ÷ 2` (as `2 Wc(h) < T`); with
    `c = 0` (then `i < h`), `Z(i) ≤ L · Wc(h − 1) ÷ T < L ÷ 2` (as `Wc(h − 1) = T ÷ 2 − v(h)`); so `2 Z(i) < L`. For
    `h < i < h + c`, `Z(i) + Z(h) < Z(h + c) + Z(h) = L`: the mirror gives `Z(h + c) = L − Z(h)`, and
    `Z(h + c) − Z(i) = Σ d(n)` over the cruise ticks `n = i + 1 … h + c`, at least one of them, and each such move has
    `d(n) ≥ ⌊κ D_v⌋ ≥ 1` (review r12, finding 6: an interior move has `d(n) > κ D_v − 1`, so the integer `d(n)` is at
    least `⌊κ D_v⌋`, and the middle move has `d(n) ≥ κ D_v`; `κ D_v > 1` because the cruise case has
    `L > 2 P(top) ≥ 2 D_v`, so `κ > 2 ÷ 3`, and `D_v ≥ 60,000`). Round 4's `Z(h + c) − Z(i) ≥ κ D_v` is false in
    general: on the flat `L` = 1,080,002 leg, `i` = 17 and `h + c` = 18 give 56,842 against `κ D_v` =
    56,842.2105…; the conclusion `Z(i) < Z(h + c)` needs only the integer bound.
  `wb` starts at `Wc(min(i, h))` and each braking tick subtracts the law's step it unwinds; restore recomputes it.
  Without a cut, `N_eff = N`.
- **`u_abort`** (for §5.3) is `d(i)`, the displacement of the last tick moved, and `v₀` for `i = 0`; it follows from
  the plan and `cut`, so restore recomputes it. When `i` is the middle move it can be `W(i) + 1`, one above `D_v` in a
  cruise; §5.3 clamps it before rounding.
- **The drop-out** happens when `index = N_eff` (review r3, finding 1: one rule for every case):
  - at stage 6 of the cut leg's last tick when `N_eff > i`;
  - **at once, in stage 1, when `N_eff = i`** (only `i = 0`, an Abort in the Engage's own batch): after `QT_ABORTED`,
    Cooldown with `T_abort` from `u_abort = v₀`, `QT_DROPPED`, and the ship is **settled** for the rest of the tick
    (§7.3): it stays where the departure put it, in `F` at `S`, with the exit velocity and zero angular velocity.
  In both, no reframe: the ship stays in `F` at its exact position, with the exit velocity (§7.2) and zero angular
  velocity; `QT_DROPPED`; Cooldown with `T_abort`. From the next tick it is an ordinary ship in `F`, and F5's stage-6
  rule applies to it.
- **The settled incarnation** (review r3, finding 6). Settled is a mark on the incarnation `(id, generation)` for the
  rest of the executing tick; it never survives the tick, so no checkpoint holds it. Later commands of the same batch
  on that incarnation: `UC_THRUST` and `UC_REFRAME` are `DENIED` (as for a ship in Transit: nothing may move it this
  tick); quantum orders find Cooldown (4, Abort 15); `UC_DEMAND` is latched as usual (the model is not stepped this
  tick); seats and pilot transitions apply (they move nothing). `UC_DESTROY` applies and the mark goes with the
  incarnation; a `UC_CREATE` re-creating the id in the same batch makes a new incarnation that is **not** settled and
  receives its ordinary tick.
- **Why this law.** The client switches the envelope to an emergency state whose motion was not traced; mirroring the
  moves made is the plan's own law, keeps the arithmetic exact, and stops the ship. Trigger and consequence in §14.

## 7. Departure, arrival and the tick

### 7.1 Departure (stage 1, the Engage order)

Checked in §4.4's order; then, as one atomic change:
1. `v₀` (§6.3), from the ship's state before the reframe.
2. **The departure reframe** into `F` with F4's `carry` at `q(k₀ − 1)`: position and orientation by the link algebra;
   the membership epoch and the ship's own frame epoch increment, as any reframe. When the ship's frame is already
   `F`, nothing is reframed and no epoch moves. A refused carry refuses the order (code 14) and changes nothing.
3. The ship's angular velocity becomes 0 and its orientation is held for the whole leg (**Declared**: no
   auto-alignment and no rotation in transit; Engage required the current angle within the process limit, code 18).
   The carried velocity is replaced by the leg's each tick. **The actuation summary is set to zero** here (review r4,
   finding 10: mode SCM, every demanded and applied fraction 0; the ship's pilot, which `UcActuation` also
   publishes, is untouched), so neither the departure tick nor a settled tick after an `index = 0` Abort (which skips the transit
   step that would zero it) republishes the previous tick's thrust fractions.
4. The route (§6.1), the obstruction test (§6.2), the plan (§6.4) and the engage-time bounds (§9); any refusal undoes
   steps 1–3 (they are computed before anything is committed).
5. `state = Transit` with §4.3's fields; `QT_DEPARTED`.

The leg's first tick moves at stage 4q of the same tick `k₀`; its last tick is `k₀ + N_eff − 1`.

### 7.2 Arrival (stage 6 of the last tick of a leg that was not cut)

The leg ends at `A` exactly. **The arrival reframe** carries the ship from `F` down to the destination's frame `D` (and on
to the final containing frame `G`, below) at `q(k)` (F5 §2.4's convention for stage 6), as **one** frame change:
- **position** by the link algebra (`down` positions, F4 row 9), **orientation** composed down the links;
- **velocity: the exit velocity** `eᵢ = round_half_away(v₀ Δᵢ ÷ L)` (row F6-8), rotated down each link with
  `rotate_t` and **no `Ω × r` term** (row F6-9; **Declared**: the client moves the ship in its zone's coordinates, so
  it leaves quantum at `v₀` relative to the **final containing frame `G`**, the frame it is committed into (review
  r16, finding 2: rotated through every link from `F` down to `G` with no cross term, the velocity is the exit velocity
  in `G`; in `D`, when `G` is a spinning moon below it, its carried value includes the moon's own `Ω × r`); at
  Hurston's 1,050 km the dropped term is 739 m/s);
- **angular velocity** 0.

**Grid membership, checked on the carried position** (review r1, finding 10). For every body frame `B` on the path
from `F` (exclusive) down to `D` (inclusive), the carried position in `B`'s coordinates must lie in `B`'s grid sphere,
by F3's closed containment arithmetic. **This runtime check is authoritative for every chain** (review r6, finding
4): a failure is a refused arrival (`QT_DROPPED`, below), whatever admission said. Admission (§9) also requires, for
every body ancestor `B` of a destination's frame (inclusive), `|marker in B| + arrival radius + h ≤ r_B`, with
`h = 1 m` (F5's exit band), the marker carried into `B` at the epoch orientation. That is the client's design rule
(`sub_1455e3c30`), and it makes a refusal impossible on chains whose links add less than `h − ε_A` of error: a body
directly below the route frame through spinning links only (F5 §2.4: below 0.39 m per spinning link at the 2⁴⁸ µm grid
cap; about 5 mm at Hurston, so the Phase 1 route cannot drop out this way). **It is not a guarantee in general:** a
static rotated link also errs when F4 applies its quantised matrix and transpose, in proportion to the offsets it
carries (F4's per-link recurrence, `WP-F4-flight-rules.md` "Numerics of a link"), and the 1 m band does not bound that
at large offsets. Astra's construction: an intermediate static frame with `world.json`'s station quaternion, a body
at (10¹², 0, 0) m in it, an arrival 1,050 km along the route frame's +X from the carried marker: the carried
body-frame radius is about 1,050,965.6 m, so a grid of 1,050,001 m passes the margin and fails the runtime check.
F6 does not derive a per-chain admission margin from F4's recurrence (it would depend on every offset of the chain
and buy nothing on the route); it tests that drop-out instead (§12). **Nested bodies:** the arrival is one crossing
however many body grids it enters (Declared): one membership increment, one event, not F5's one crossing per level.

**The arrival frame owns the endpoint** (review r4, finding 8). F5's membership by end position must agree with the
committed frame, also below `D`: an arrival point can lie inside the grid of a child body of `D` (a moon of the
destination planet) while clearing every obstruction sphere, and F5 would enter the moon on the next tick with no
motion at all. So, before committing, the arrival continues F5's **entry** loop below `D` on the carried position at
`q(k)`: while a child body of the current frame contains it (F3's closed containment, at most one sibling by F5's
admission), the arrival frame moves down into it. Call that **final containing frame `G`** (`D` itself, or a body
below it). The arrival is committed into `G`, still as one crossing and one `QT_ARRIVED`; the grid checks above run for
every body frame on the path from `F` (exclusive) down to `G` (inclusive). **What this guarantees, exactly** (review r7, finding 2;
review r8, finding 5): at `q(k)`, for the arrival position, the endpoint is inside the grid of **every body frame the
arrival tested** (each body on the path from `F` to `G`) and inside no child **body** grid of `G`, so F5's rule (which
crosses body grids only, `world.rs`), evaluated on that position, would change nothing. Nothing is claimed about
**non-body** grids: a station's grid is not a membership rule, and a leg to a station destination commits the ship
into the station's frame at the arrival radius, far outside its grid (the route fixture's station box extends 500 m per
axis, its arrival radius is 24 km). Nor does it freeze the frame afterwards: from tick `k + 1` the ship is an ordinary
ship, and F5's crossings apply to its new end position. Whether that position changes membership depends on the
ship's motion on `k + 1`: its exit velocity, and any demand latched during the leg (§7.3: `UC_DEMAND` is latched in
Transit and the model steps with it from `k + 1`). A ship whose endpoint lies just inside a child moon's grid with an
outward component of exit velocity (1,500 m/s is 25 m a tick) can cross F5's 1 m exit band on `k + 1`: that is an
ordinary, unevented F5 crossing, not a second arrival. A refusal in this continuation is a
refused arrival (failure, below). What the arrival publishes, and what it does not, is §8.1's (review r5, finding 5).

**Success**, in one of two forms, decided by comparing the route frame `F` with **`G`**, never with `D` (review r3,
finding 11; review r5, finding 4: with `F = D` = a planet and the endpoint inside its moon's grid, comparing with `D`
would claim no epoch change while the ship changes frame):
- **`G ≠ F`** (the reframe from `F` down to `G` commits and every grid check passes; Green Glade → Hurston, and also
  `F = D` = a planet with the endpoint inside its moon's grid): the membership epoch and the ship's own frame epoch
  increment **exactly once**;
- **`G = F`** (then `D = F`: a ship that engaged from inside its destination's frame, beyond the arrival radius, whose
  endpoint lies in no child grid): nothing is reframed, the grid checks are vacuous (no body frame lies strictly below
  `F` on the path), and **no** epoch moves;
- either way, **exactly one `QT_ARRIVED`** for the leg, at that tick — the F0 witness; the ship is in `G` at `A`
  carried into `G` at `q(k)`; the exit velocity (rotated down to `G`) and angular velocity 0 are installed; Cooldown
  with `T_cool`.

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
  order, after the stage-1 events. **Within one ship** (review r10, finding 7) stage 3q runs, and emits, in this
  order: the cooldown step (`QT_READY`), the spool step (`QT_SPOOLED`), then the calibration step and its sample
  (`QT_CALIBRATED` or `QT_CALIBRATION_LOST`). A ship that finishes its spool and its calibration on one tick emits
  `QT_SPOOLED` then `QT_CALIBRATED`: on the route fixture, Target at tick 1 and Spool at tick 73 put the 318th spool
  tick and the 300th calibration step both at **390**, gated as that ordered pair on both targets.

## 8. Publication, ABI and encoding

### 8.1 ABI v3.3 (`UC_CAP_QUANTUM` = 32,768)

- **`UC_QUANTUM` = 21** with `UcQuantumOrder` (§4.2), 24 bytes used of the 96.
- **`UcQuantum`** (**104 bytes**, `UC_QUANTUM_SIZE_V3_0`), one per ship, entity id order, an optional publication array
  under F1's extension rule (buffers and publication v3.3 cover it together; mixed coverage is `UC_INVALID`). Every
  field is a function of the stored state and the content (review r3, finding 12; sweep: no "last value" without its
  stored source):

  | Field | Type | In Transit | Outside Transit |
  |---|---|---|---|
  | `size`, `version` | `u32` ×2 | | |
  | `entity`, `generation` | `u64` ×2 | | |
  | `state` | `u32` | 3 | §4.1 |
  | `phase` | `u32` | the segment of the **tick just moved** (tick `index`): stage one 1, stage two 2, cruise 3, braking 4 (ticks after a cut are braking) | 0 |
  | `destination` | `u32` | the leg's destination + 1 | `target` |
  | `flags` | `u32` | bit 5 the leg is cut | from the stored `sample` only: with a sample (`requirement ≥ 1`), bit 0 `calibration ≥ requirement`, bit 1 `cos_ppm ≥ c_process`, bit 2 `cos_ppm ≥ c_warning`, bit 3 the delay elapsed, bit 4 inside an obstruction sphere; bit 6 the sample is unavailable (§5.2); all 0 without a target |
  | `spool`, `spool_ticks` | `u32` ×2 | 0, the asset's | the state's, the asset's |
  | `calibration_ppm` | `u32` | 0 | `min(10⁶, ⌊10⁶ × calibration ÷ requirement⌋)` in `u128` (the product reaches 2⁷⁰), with the sample's requirement; 0 without a sample or when it is unavailable |
  | `route_frame` | `u32` | `F` (which may be the root frame, 0) | 0 |
  | `departure_tick`, `arrival_tick`, `cooldown_end` | `u64` ×3 | `k₀`, `k₀ + N_eff − 1`, 0 | 0, 0, the state's |
  | `travelled_mm`, `length_mm` | `i64` ×2 | `⌊travelled ÷ 3,600,000⌋`, `⌊L ÷ 3,600,000⌋` (row F6-15) | 0, 0 |
  | `speed_mm_s` | `i64` | the effective plan's displacement of the tick just moved (tick `index`: `d(index)` without a cut, the mirrored ramp move after one, §6.6), in mm/s, half away | 0 (the ship's own motion is in its `UcMotion`) |

  Size: 8 + 16 + 8 four-byte fields (32) + 3 ticks (24) + 3 `i64` (24) = 104 bytes. A ship in Transit at a
  publication has moved at least one tick (`index ≥ 1`: a leg moves on its Engage tick, and a settled drop-out has
  left Transit), so "the tick just moved" always exists; its displacement follows from the plan, `cut`, `index` and
  `w`/`wb` (§6.4–6.6). After an arrival or a drop-out the leg is gone and the fields are the "outside" column's: the
  leg's last motion is in the ship's `UcMotion` (its exit velocity) and in that tick's events. So a restore is
  restore-equal (§8.2) at a segment boundary, after an arrival and after a drop-out: `UcQuantum` is a function of the
  stored state; the tick's events are not republished (F1's restore starts a new history revision).
- **What the arrival publishes** (review r5, finding 5). On the arrival tick the ship is already in Cooldown with
  `target = 0` and the leg cleared, and `QT_ARRIVED` carries only the entity, its generation and the code. So the
  destination is **not** in the arrival publication: its `UcQuantum` has `state` 4, `destination` 0 and
  `cooldown_end`; its `UcEntityView` has the final containing frame `G` (§7.2) and the epochs; the tick's events hold
  one `QT_ARRIVED`. The destination is on every Transit publication, the last one (tick `k − 1`) included. A reader
  that needs both pairs the last Transit publication with the arrival's, as the tests do (§12). F6 stores no
  "arrived at" field: nothing in the rules reads one, and F7 starts from the frame the ship is in. If F7 needs the
  destination from the arrival snapshot alone, F7 adds a stored field with its restore check (§17).
- `UcBuffers` v3.3 (136 bytes: the quantum pointer, capacity and stride) and `UcPublication` v3.3 (136 bytes:
  `quantum_count` and a reserved word). Sizes published in the header; layout asserts in Rust and C.
- **Events** (`UcEvent`, codes from 64, after the command events of the tick, `actor` and `request_id` 0):
  `QT_SPOOLED` 64, `QT_CALIBRATED` 65, `QT_CALIBRATION_LOST` 66, `QT_DEPARTED` 67, `QT_ARRIVED` 68, `QT_ABORTED` 69,
  `QT_DROPPED` 70, `QT_READY` 71. `World::apply` (stage 1) and `World::advance` (stages 3q and 6) return them
  (`quantum::Event { entity, generation, code }`) in emission order; `Ruleset::CoreEvent` stays `Never`.
- **The event watermark** (review r3, finding 2). The host adds each tick's event count to its watermark
  (`host.rs:401`), and the checkpoint validator bounds it by `tick × UC_QUEUE_CAPACITY` (128 per tick, one event per
  command). Quantum events break that bound: a full first tick of 128 commands that creates a ship, gives it a pilot
  and spools it with `spool_ticks = 1` publishes 129. The bound is re-derived from every event source:
  - each command, system commands included, emits **at most one** ordinary event (review r15, finding 3): an executed
    command emits one, and a live `UC_THRUST` that was fresh at admission but expired before its target tick receives
    a `STALE` receipt and **no** event, as today (`host.rs`; F6 keeps that path): at most `UC_QUEUE_CAPACITY` = 128;
  - a quantum order emits at most 2 more (Engage: `QT_DEPARTED`; an `index = 0` Abort: `QT_ABORTED` and `QT_DROPPED`;
    Target, ClearTarget, Unspool: `QT_CALIBRATION_LOST`): at most 256;
  - stage 3q emits at most 2 per ship (`QT_SPOOLED` with `QT_CALIBRATED`; or `QT_CALIBRATION_LOST`; or `QT_READY`),
    and stage 6 at most 1 per ship in Transit, never in the same tick as its stage 3q: at most `2 × limits::LIVE`;
  - **registrar transitions** (review r4, finding 2): in a bound session the host queues the registrar's pilot
    transitions as system commands, outside the callers' 128 (`host.rs:241`, `session.rs:66`), at most one per ship
    per tick, each emitting a command event: at most `limits::LIVE`.

  **`UC_EVENTS_PER_TICK_MAX` = 3 × `UC_QUEUE_CAPACITY` + 3 × `limits::LIVE` = 3 × 128 + 3 × 65,536 = 196,992**,
  published in the header.
  - **The validator** accepts `watermark ≤ tick × UC_EVENTS_PER_TICK_MAX` (in `u128`) and any `watermark ≤ u64::MAX`:
    every state a completed tick can leave restores and publishes (review r4, finding 3).
  - **The host** never lets the watermark overflow: under the counter exhaustion policy below, a call that advances
    the session is refused before any mutation unless `watermark + n × UC_EVENTS_PER_TICK_MAX ≤ u64::MAX` for its `n`
    ticks, and the session then becomes terminal. A restored session whose watermark lies above that headroom
    publishes and checkpoints normally and refuses its next step. (About 9.4 × 10¹³ ticks at the maximum rate.)
  - **Only offline, unbound sessions checkpoint** (review r5, finding 6): `uc_checkpoint` and `uc_restore` return
    `UC_UNSUPPORTED` for a registrar-bound session (`ucsim/src/lib.rs`), so the validator's bound is exercised offline,
    where it is still an upper bound (an unbound session has no registrar transitions); the bound session's own guard
    is the host's pre-tick check.
  - **The expired-thrust path** (review r15, finding 3): a live-mode host tick that holds an expired `UC_THRUST` and a
    quantum transition (an Engage): the thrust's receipt is `STALE` with no command event, the Engage's command event
    and `QT_DEPARTED` follow in order, and the watermark advances by exactly the number of events emitted.
  - **Tests**, split by what each session supports: (i) **bound, measured**: one tick with a full caller queue (128
    commands, among them quantum orders that emit their extra events), registrar transitions for many ships and the
    stage-3q events of many ships; the tick's events are counted by source (caller commands, registrar commands,
    quantum), their total exceeds the old `128 × tick` bound and stays within 196,992, and the watermark advances by
    exactly that total; no checkpoint is attempted there (it is `UC_UNSUPPORTED`, asserted); (ii) **unbound, round
    trips**: an offline session whose tick carries more than 128 events (a full caller queue with quantum events and
    many ships' stage-3q events) is checkpointed and restored, restore-equal (§8.2: its 129-plus events are not
    republished; the next tick's are compared); and a session restored at tick `K`
    with its watermark at exactly `u64::MAX − UC_EVENTS_PER_TICK_MAX` steps one tick that emits one event, is
    checkpointed and restored, restore-equal, and refuses its following step under the exhaustion policy below.
- **Refusal receipts** (review r1, finding 5; r2, finding 6; r3, finding 13). A `DENIED` `UC_QUANTUM` receipt whose
  subject is a live ship and whose order fails a quantum check carries `result = (21 << 32) | code`, `code` in 1–21
  (a 64-bit value: the header's `UC_QUANTUM_REFUSAL_TAG` is `21ull`, and its trailer asserts that refusal 1 encodes as
  `0x0000001500000001`; PR 2 review r5, finding 1). The generic subject outcomes keep F1's contract: an id never created or naming a body is `DENIED` with result 0, a
  stale incarnation `STALE` with result 0 (§4.2). The high word makes a tagged value self-describing. **The checkpoint
  contract is amended with it, and validates only the representation:** `ucsim::checkpoint::terminal` accepts a
  non-zero `result` for an applied create (as now: its generation non-zero and its result the lane, or a minted id) —
  **whatever its value**, so a create that legitimately requested the id `(21 << 32) | 1` restores — **or** for a
  `DENIED` receipt whose `result` is exactly `(21 << 32) | c` with `1 ≤ c ≤ 21`, **on a non-zero lane and with
  `1 ≤ generation ≤ u32::MAX`** (review r6, finding 10: lane 0 admits only minted Creates, and a tagged refusal names
  a live ship, whose incarnation's generation is at least 1); anything else is refused as today.
  A saved lane receipt does not record the kind of command that produced it, so restore cannot and does not check
  that a tagged result came from a `UC_QUANTUM` (the lane and generation checks above need no command kind); that is the executor's property, tested at execution. The lane's latest
  receipt (`uc_lane_receipt`) returns the same words.
- **The counter exhaustion policy** (review r14; owner-directed, **Declared**, §9, §13, §14). The session's 64-bit
  counters (the tick, the event watermark, the publication serial and revision, and a bound session's registrar
  final tick, `origin + tick`) cannot be exhausted in practice: at 60 Hz the tick counter lasts about 9.7 × 10⁹ years,
  and the watermark at the maximum event rate about 9.4 × 10¹³ ticks. The only realistic way near an edge is a
  checkpoint written there, and that writer is trusted (§8.2's policy). So F6 specifies one rule instead of
  end-of-counter behaviour per entry point:
  - **every entry point that would advance a session** (`uc_step(n)`, the live worker's tick, `uc_run_corpus`, and
    anything else that steps; admission touches none of these counters) checks, **for the whole call and before any
    mutation**, that completing it cannot exhaust any of these counters, in `u128`: `tick + n ≤ u64::MAX`,
    `watermark + n × UC_EVENTS_PER_TICK_MAX ≤ u64::MAX`, `serial + n < u64::MAX` (one publication is kept in reserve,
    for the cancellation `uc_stop` publishes), and in a bound session `origin + tick + n ≤ u64::MAX`. For
    `uc_run_corpus` the check covers every tick of the run and comes **before its first admission or output write**;
    for the live worker, before each tick, **under the host lock and before anything the tick writes**, including the
    scheduler's `last_tick_lateness_ns` store that today precedes `Shared::step` (review r15, finding 2: a refused tick
    must not publish its lateness through `uc_status`);
  - a failing check refuses the call (`UC_INVALID`) with nothing changed, and **the session becomes terminal** through
    F1's existing terminal path: its terminal error records `UC_INVALID` (a panic records `UC_PANIC`), and later calls
    behave as for any terminal session (status, stop and destroy remain available; other calls report
    `UC_POISONED`). No receipt recovery, cancellation publication or further read is promised beyond what that path
    already gives;
  - consequently `Host::publish`'s serial and watermark `expect`s are unreachable (they become checked returns), the
    live worker refuses instead of calling `expect` on its step, and no revision rollover is needed (the revision
    advances only on restore, where `reset_history` already refuses an exhausted revision before replacing the host).
  The arithmetic that stays: `uc_schedule` forms `next_tick` with `checked_add` and reports `next_tick = 0`,
  `next_deadline_ns = 0` when the sealed tick is `u64::MAX` (a session may still reach that tick, since the step that
  takes it there exhausts nothing); the scheduler's debt reset and the registrar's pilot transitions form `tick + 1`
  with `checked_add` and do nothing when it fails. Removed by this policy (review r12–r13 machinery): the revision
  rollover at the final cursor, `uc_stop`'s non-publishing fallback, the live worker's separate exhaustion contract.
  **Tests**, one per counter, each with a command due on the first tick: a call whose completion would exhaust the
  tick, the watermark, the serial, or (bound) the registrar's final tick is refused `UC_INVALID`; the host's
  checkpoint encoding (read in process by the test), the pending queue and any output buffer are byte-identical before
  and after; and the session reports terminal (`uc_status`'s terminal error `UC_INVALID`). The same for
  `uc_run_corpus` (a due command, nothing admitted, no row written) and for the live worker (injected counters; no
  panic; a seeded `last_tick_lateness_ns` survives the refusal, as do the sealed tick and the pending count, and the
  terminal error is `UC_INVALID`; review r15, finding 2).
- `cbindgen` regenerates the C header; the game's records and the RPC snapshot gain the quantum view (it compiles and
  its corpus run equals `uc-bot`; presentation is F9's).

### 8.2 Registry encoding 4, checkpoint v6 (`UCN1CP06`)

Each ship row gains, after its model state, the `QuantumState` in this order (little-endian):
`state u32`, `spool u32`, `target u32`, `target_tick u64`, `calibration u64`, `cooldown_end u64`,
`sample_requirement u64`, `sample_cos i32`, `sample_flags u32`, `leg flag u32`, and when the flag is 1:
`route_frame u32`, `destination u32`, `departure_tick u64`, `start [i128; 3]`, `delta [i128; 3]`, `length i128`,
`v0 i64`, `n1 u32`, `n2 u32`, `h u32`, `c u32`, `t i128` (the law's total `T`), `cut u32`, `index u32`, `w i128`,
`wb i128`, `rem [i128; 3]`, and **the departure's inputs** (review r8, finding 1): `origin_frame u32` (the frame the ship was
in at the Engage order: the registry root `0` or a content frame; never a ship frame, which refusal 9 excludes; review
r9, finding 1), `origin_pos [i128; 3]` (its position
there, s-units) and `origin_q [i32; 4]` (its quantised orientation there).

- 56 bytes always, plus 324 for a leg. The state hash covers it; the golden encoding test
  (`canonical_encoding_golden_bytes`) gains a ship in Transit, one with a cut leg and one with a sample, written from
  this specification.
- `UC_CHECKPOINT_MAX_BYTES` grows by 380 bytes per live entity (every ship in Transit); the published ceiling is
  re-derived. `RULES_VERSION` becomes 4.
- **Nothing outside it is needed to continue** (review r2, sweep): every value a later tick, event or publication reads
  is either stored here or a function of stored state and content (the plan from `v0` and `length`, each displacement
  from the plan, `w`/`wb` and the tick's number, `u_abort` from the plan and `cut`); stage-3q values are recomputed
  each tick and their published copy is the stored `sample`; the settled mark (§6.6) lives only inside a tick.
- **Restore-equal** (review r6, finding 8), the one comparison every round-trip test in this brief means. F1's restore
  publishes once at the restored tick under a **new history revision** with empty event, receipt and tombstone arrays
  (`Host::reset_history`), so the restored publication is never compared field for field with the original. A round
  trip at tick `K` is restore-equal to the uninterrupted run when:
  - **equal at `K`:** the tick, the watermark, the state hash and its part hashes, every frame view (`UcFrame`) and
    entity view (`UcEntityView`), every `UcQuantum`, `UcMotion` and `UcActuation`, and every lane's recoverable receipt
    (`uc_lane_receipt`);
  - **asserted on their own at `K`:** the cursor belongs to the **receiving** session (review r7, finding 7:
    `reset_history` starts from the receiver's previous cursor, and the corpus restores an epoch-1 run into a fresh
    epoch-2 host, `ucsim/src/corpus.rs`): it keeps the receiver's epoch and advances the receiver's revision by one,
    never the saving session's; and the restored publication's events, receipts and tombstones are empty;
  - **equal from `K + 1` on:** every replayed tick's whole record (events, receipts and tombstones included) and
    canonical state hash, through the end of the case; cursors are not compared (they are the receiver's).
  - **The short form**, for sweeps over many ticks of one timeline (review r8, finding 8): restore-equal at `K` and
    equal at `K + 1` only, against the single uninterrupted run; a sweep names the few anchors that get the full
    form. Its cost is linear in the number of checkpoints.
  - **Both restore paths:** each round-trip test that this brief names runs a **same-session** restore (into the
    session that saved it: same epoch, its revision + 1) and a **fresh-session** restore (into a new host with another
    epoch, as the corpus does: that epoch, revision + 1), and both are restore-equal to the uninterrupted run.

**The restore policy** (review r11; owner-directed, recorded as Declared, §13 and §14). Restore accepts exactly the
states that are:
- **well-formed**: every stored field in its range (enumerations, indices, ticks ordered, positions in F4's range,
  canonical quaternions, every tick sum representable), and every **derived** value equal to its recomputation from
  the other stored fields and the content; and
- **closed under stepping**: from an accepted state, every tick the rules can execute, under any admitted command or by
  autonomous progression (spool, calibration, the leg, cooldown, F5's crossings), leaves a state that restore accepts
  again, and stepping never overflows, panics or breaks an invariant of this brief.

Restore does **not** prove that the state was reachable from creation; the host that wrote the checkpoint is trusted
for history. A forged but well-formed checkpoint can therefore, for example, restore a Cooldown that no leg produced
and then publish its `QT_READY`, or a stored sample whose requirement differs from what the drive would compute. That
is the Declared consequence. The reachability-style checks already below (`k_dep`, the early-cooldown bound, the
calibration and spool bounds, the created state at pilot epoch 0, Cooldown only with a reachable destination, the
Transit epoch minimum) stay because each is cheap, reads only stored state and content, and **preserves closure** (each
bound grows with `K` at least as fast as the bounded quantity, or the bounded state cannot be entered by stepping
without satisfying it); no new reachability check is added. Every check is classified for the tests (below): an
**ill-formed** field (out of range, non-canonical, overflowing) and a **derived** field that disagrees with its
recomputation are refused; a **historical input** (`v0`, the departure pose within its consistency checks, the sample's
requirement and cosine, `target_tick`, the cut within its predicate) is range- or consistency-checked only, and an
in-range alternative restores and steps.

**Restore validates every saved field that affects later motion, events or timing** (review r1, finding 9; review r3,
finding 7; sweep), by that policy; any failure refuses the checkpoint. For the checkpoint's tick `K`:
- **Order: representation first, then recomputation, then comparison** (review r9, finding 2 and sweep). Restore
  first checks every stored field's representation, using no stored value as an operand before its own check passes:
  enumerations in range (`state`, the leg flag); indices (`target`, `destination` against the destination count;
  `origin_frame` is the root `0` or a content frame; `route_frame` a frame of the registry); ticks ordered (`target_tick ≤
  K`, **`1 ≤ departure_tick ≤ K`** before `departure_tick − 1` is formed); **every stored historical position in F4's
  range** (`origin_pos`, `start`: `position::in_range`, as F4 checks the current pose, before any carry or rotation
  uses it); **`origin_q` canonical** (`is_canonical()`, before `matrix()`, which divides by its squared norm; an
  all-zero quaternion is refused, not evaluated); `v0 ∈ [0, E_v]` and `length ≥ 2²⁰` (`length` is only compared, never
  a divisor: every division uses the recomputed `L`); `cut ≤ index`. Only then does it recompute (the marker, `A`,
  `L`, the plan, the departure carry, `R_dep`, the sample's consequences) from validated inputs, and compare each
  stored derived value (`delta`, `length`, `t`, `n1 … c`, `w`, `wb`, `rem`, the held orientation) with its
  recomputation. A malformed historical input is refused through `uc_restore` (`UC_INVALID`), each tested on its own:
  an all-zero and a non-canonical `origin_q`, an `origin_pos` and a `start` one s-unit beyond F4's range,
  `departure_tick = 0` and `departure_tick = K + 1`, `origin_frame` naming no frame and naming a ship frame.
- **Equal epochs on every live ship** (review r11, finding 1; closure): a ship's membership epoch and its own frame's
  epoch are equal, whatever its state (both start at 1, and every reframe and F5 crossing advances both). Requiring it
  in Transit only broke closure: a Spooled checkpoint at `(1, 2)` restored, Engaged to `(2, 3)` and produced a Transit
  checkpoint restore refused. Gated by that forged Spooled checkpoint (refused) and a legal station-to-star departure
  round trip (`(1, 1)` before, `(2, 2)` after, restore-equal).
- **The remaining demand hold** (review r12, finding 2; an F4 restore amendment, §15): a latched demand's
  `expires.saturating_sub(K) ≤ HOLD_MAX` (600 ticks, F4's admission limit). An expired latch (`expires ≤ K`) stays
  valid. A demand latched during Transit is obeyed from the first model step after arrival, so an over-long remaining
  hold would steer the ship beyond F4's contract without a refresh. Tests: remaining holds of 600 restored and 601
  refused at the last Transit publication; after arrival, the first model step obeys the restored demand and its
  expiry falls at `expires`; an expired latch restores.
- **The latch's authority** (review r13, finding 2; an F4 restore amendment, §15): a present latch has a non-zero
  pilot and `1 ≤ latch.epoch ≤ ship.pilot.epoch`. F4 obeys a latch only while its `(pilot, epoch)` is the ship's
  (`flight::effective`), so a latch from a **future** epoch would gain authority at a later handoff that never issued
  it: a ship at `(A, 7)` restored with an unexpired latch for `(B, 8)` would obey B's demand once `UC_PILOT(B, 8)`
  applies. Tests: that latch refused; a legitimate older latch (`(A, 7)` on a ship whose pilot is `(A, 7)`) restores
  and stays inert after the handoff to `(B, 8)` (the first model step after it runs `Demand::ZERO`).
- **Pilot epoch zero** (review r9, finding 5): a ship whose pilot epoch is 0 has never had an applied `UC_PILOT`, so
  no quantum order can have applied (every order needs the occupied pilot's tuple, §4.2); its quantum state must be
  the created one (Idle, every field 0, no leg); and **its pilot holder must be 0** (review r10, finding 1: F4's
  restore accepts a non-zero holder at epoch 0, and such a ship could restore, apply `Spool(A, 0)` and produce a
  checkpoint F6 refuses). `epoch == 0 ⇒ holder == 0` joins the ship checks (it amends F4's restore validation, §15).
  A pilot who departed and then released the seat leaves a vacant seat with a **positive** epoch, and that leg restores
  and continues (tested beside the forged `(holder A, epoch 0)` tuple on an otherwise pristine ship, refused).
- **Every state:** `state ≤ 4`; the leg present exactly in Transit; `target ≤` the destination count, 0 in Transit and
  Cooldown; `target_tick ≤ K`, and `target_tick = 0` exactly when `target = 0`; **Cooldown only when the ship's
  drive can reach at least one destination** (review r9, finding 5; review r10, finding 4): one whose
  `on_parent_surface` is false **and** that the drive's range can reach beyond its arrival radius: the range is
  unbounded, or `range2_s > R_s²` with `R_s = 3,600 × arrival_radius_um` (a leg needs `|d| > R_s` for refusal 10 and
  `Σ dᵢ² ≤ range2_s` for 21, so an integer `Σ dᵢ²` in `(R_s², range2_s]` must exist). This reads only immutable content
  (no route search). Without such a destination no Engage can have succeeded, and a restored Cooldown would emit a
  `QT_READY` no run can emit (the admitted 1 m-range drive in a bundle whose only destination is a 24 km station is
  refused). Transit's own destination is checked below; `calibration ≤ max_ppm`, 0 in Transit
  and Cooldown; `cooldown_end > K` in Cooldown and 0 otherwise, and **`cooldown_end − K ≤ T_cool`** of the asset (no
  forged field can hold the drive in Cooldown longer than a real one; review r4, finding 6; `T_abort ≤ T_cool` by
  §5.3's clamp, so a real abort cooldown passes).
- **The spool, bounded by the time it takes** (review r5, finding 7). A Spool order at tick `s ≥ 1` counts `s` as its
  first spooled tick (§5.1), so at the end of tick `K`: in Spooling `1 ≤ spool < spool_ticks` and `spool ≤ K` (it
  started at `s = K − spool + 1`); in Spooled `spool = spool_ticks` and `K ≥ spool_ticks`; 0 in the other states.
- **The earliest departure** (review r5, finding 7). Per asset, `step_max = round_half_away(rate_ppm ÷ 60)` (the step
  at perfect alignment, `cos_ppm` = 10⁶) and `n_cal = ⌈min_ppm ÷ step_max⌉` (the fewest progress ticks that can reach
  the smallest requirement), and **`k_min = 1 + max(spool_ticks, delay_ticks + n_cal)`**: Engage at `k₀` needs the
  spool finished by the end of `k₀ − 1` (so `k₀ ≥ 1 + spool_ticks`) and `n_cal` progress ticks after the delay of a
  Target at tick 1 or later, all before `k₀` (so `k₀ ≥ 1 + delay_ticks + n_cal`). No ship departs before `k_min`, and no
  leg can have ended before it. Golem: `step_max` 16,666,667, `n_cal` 300, `k_min = 1 + max(318, 90 + 300)` = **391**,
  which is exactly the route's departure with Spool and Target at tick 1 (§12): the route is the earliest legal leg.
- **Calibration that could not have happened yet** (review r4, finding 6; review r5, finding 7): `calibration = 0` in
  Idle, without a target, and while the delay is pending (`K − target_tick < delay_ticks`). Otherwise progress can
  only have run on ticks that are both after the delay and inside the current spool (Unspool and a retarget reset it):
  `calibration ≤ n × step_max` (in `u128`) with `n = K − target_tick − delay_ticks + 1` in Spooled and
  `n = min(spool, K − target_tick − delay_ticks + 1)` in Spooling. A Spooled ship just retargeted with a forged
  progress equal to its requirement is refused; so is a Golem that held its target in Idle for 400 ticks, spooled for
  one tick (`spool` 1) and claims more than one step of progress.
- **What the stored sample decides** (review r6, finding 7). The sample is the record of this tick's stage 3q, and the
  state at the end of the tick is the state stage 3q ran in (no order follows stage 3q; a Spooling ship that becomes
  Spooled there was eligible either way). Call the tick's step **eligible** when the state is Spooling or Spooled, the
  delay bit (bit 0 of `sample_flags`) is set, the sample is available (bit 2 clear) and unobstructed (bit 1 clear).
  Then the band of `sample_cos` decides what §5.2 did this tick, and restore applies that step to the **bound on the
  progress before it** (review r7, finding 1: round 6 bounded only the result, so with `rate` 60 per s,
  `min = max` = 1 and `sample_cos = c_process` = 500,000 on the first eligible tick it admitted 1,000,000 where
  500,000 is the only reachable value, and the restored ship could Engage a tick early). With `n` as above (the
  ticks that could carry progress, this one included; `n ≥ 1` whenever the delay has elapsed in Spooling or Spooled),
  the progress before this tick is at most `P = (n − 1) × step_max` (in `u128`), and:
  - eligible and `sample_cos < c_warning` (beyond the warning angle): progress was **reset**, so `calibration = 0`;
  - eligible and `sample_cos ≥ c_process` (in band): progress became `min(previous + step, requirement)` with
    `step = round_half_away(rate_ppm × sample_cos ÷ (60 × 10⁶)) ≥ 1` and the sample's requirement, so
    `min(step, sample_requirement) ≤ calibration ≤ min(P + step, sample_requirement)`;
  - eligible and in the stall band, or with the delay elapsed in Spooling or Spooled but obstructed or unavailable:
    progress was unchanged, so `calibration ≤ P`;
  - delay pending, Idle, or no target: `calibration = 0` (above).
  A Spooled ship whose saved sample says it was beyond the warning angle with progress kept is refused: restored, it
  could re-align and Engage without calibrating again. On review r7's drive, the first eligible tick with the full
  1,000,000 is refused and the legal 500,000 restores. Legal witnesses that keep progress (a stalled sample, an
  unavailable one, an obstructed one, each within `P`) restore.
- **The actuation summary in Transit** (review r6, finding 7): a ship in Transit has its actuation summary zero (mode
  SCM, every fraction 0), as departure sets it and stage 3 keeps it (§7.1, §7.3); anything else is refused.
- **The sample:** all zero exactly when `target = 0`; otherwise `sample_flags` has only bits 0–2 and its delay bit
  equals `K − target_tick ≥ delay_ticks`; with bit 2 (unavailable), `sample_requirement = 0`, `sample_cos = 0` and bit
  1 clear; without it, `min_ppm ≤ sample_requirement ≤ max_ppm` and `|sample_cos| ≤ 10⁶` (the obstruction bit and the
  cosine are records of the sample and cannot be recomputed from the end-of-tick pose; they are range-checked, not
  derived).
- **Transit, identity:** `destination` < the destination count and not a surface destination (§6.1); `origin_frame` is
  **the root `0` or a content frame** (review r9, finding 1: F1 keeps the root apart from the content frames, and
  `0` is never a content frame id; a ship in the root targeting a fixed station marker has `F` = the root =
  `origin_frame`); `route_frame` is the ship's frame and **exactly** the lowest common ancestor of `origin_frame` and the
  destination's frame (§6.1); the fixed-marker rule (§6.1) holds. **The epochs agree with the departure** (review r10,
  finding 3): both are at least 2 when `origin_frame ≠ route_frame` (the departure reframe advanced them); their
  equality is required of every live ship (below). A station-to-star checkpoint after the first move with both at 1 is refused; the root-to-station leg, which
  never reframed, restores with both at 1.
- **Transit, the departure reproduced** (review r8, finding 1: the requirement Engage compared against, and so the
  earliest departure, depends on the leg's own geometry; since review r16 the requirement and the angle are measured in `F` from
  `start` and the held orientation, and the origin inputs serve the checks that read the origin frame itself: 7, 8, 9,
  20 and the route frame's identity). From `origin_frame`,
  `origin_pos` and `origin_q` at `q(departure_tick − 1)`, restore re-runs Engage's pose-dependent steps exactly as
  Engage ran them: the carries (20), the requirement `R_dep` and the angle (18: `cos_ppm ≥ c_process`), both in `F`
  from `start` and the held orientation, which equal the up-carries of `origin_pos` and `origin_q` (§5.2's route-frame
  geometry; review r16, finding 1), the frame tests (8, 9) and the obstruction test of the ship's position (7); the departure
  reframe's carry of `origin_pos` and `origin_q` into `F` must equal `start` and the ship's held orientation exactly.
  **Of refusal 14, restore repeats exactly** (review r9, finding 4) the parts the stored pose determines: the position
  and orientation carry, the carried position's admitted range and the link checks that read the offsets. It does
  **not** repeat the parts that read the departure's motion or history, which the leg does not store: the carried
  linear velocity's range (a transverse velocity is not stored; `v0` is only its forward component) and the final body
  angular rate (the original angular velocity is not stored), the depth limit (the carried subtree at departure) and
  epoch exhaustion. Those are range-checked or not checked, and listed as such. Any failure refuses the checkpoint.
- **Transit, geometry:** `M` recomputed (it does not depend on the tick, §6.1); `A` recomputed from `start`, `M` and
  the radius by §6.1; `delta = A − start` and `length` its recomputed `L`, exactly; §9's engage bounds hold, and so do
  the Engage refusals that the saved route alone decides (review r4, finding 7): the radius (10), the range (21), the
  surface flag (11) and **the obstruction predicate (12), re-run** against every destination's sphere at
  `q(departure_tick − 1)`, exactly as Engage ran it. A self-consistent leg through a third destination's obstruction
  sphere is refused.
- **Transit, plan:** `v0 ∈ [0, E_v]`; `length ≥ 2²⁰`; `(n1, n2, h, c, t)` equal their recomputation from the asset's
  profile, `v0` and `length`; `N = 2h + c < 2³²`.
- **Transit, timing** (review r3, finding 7; review r5, finding 7; review r8, finding 1): `k_dep ≤ departure_tick ≤ K`,
  with **`k_dep = 1 + max(spool_ticks, delay_ticks + ⌈R_dep ÷ step_max⌉)`** from the leg's own reproduced requirement
  (`k_dep ≥ k_min`; the two are equal when `R_dep = min_ppm`, as on the route) (so `departure_tick ≥ 2` and
  `K − departure_tick + 1` cannot overflow). The Golem with the synthetic 1,000 km range and the marker exactly
  1,000 km away in a static identity frame needs `R_dep = max_ppm` = 10,000,000,000 (by tick 390 it could have
  5,000,000,100): `⌈R_dep ÷ 16,666,667⌉` = 600, so `k_dep` = 1 + max(318, 690) = **691**; a leg departing at 391 is
  refused and one at 691 admitted; `index = K − departure_tick + 1`;
  `1 ≤ index < N_eff` (a leg at its end would be in Cooldown); `departure_tick + N − 1 + T_cool < 2⁶⁴` (in `u128`;
  §9's `T_max` is `T_cool`).
- **Cooldown, timing:** `K ≥ k_min` (the leg that put the drive in Cooldown departed at `k_min` or later and ended no
  earlier than its departure), and **the remaining cooldown is bounded by what can have ended by `K`**, from the
  asset's own drive (review r7, finding 8; review r8, finding 2: round 7 relaxed to `T_cool` at `k_min + 1` assuming
  every drive can finish an uncut two-tick leg). With `e = K − k_min`:
  - **the earliest uncut finish**: `N_min`, the plan's `N` for `v₀ = E_v` and `L = 2²⁰` (the shortest admitted
    route at the fastest admitted start; `N` does not fall as `L` grows or `v₀` falls, because the `v₀ = E_v` ramp
    speeds bound every other ramp's tick by tick), computed once per asset at session creation;
  - if `e + 1 ≥ N_min` an uncut leg can have ended: `cooldown_end − K ≤ T_cool`;
  - otherwise the leg was cut and ended by `K`, so its abort index `i` meets **the actual finish condition** (review
    r9, finding 3: round 8 used `i ≤ e`, which admits an Abort that has made only its first braking move):
    `k₀ + N_eff(i) − 1 ≤ K` with `k₀ ≥ k_min`, that is `N_eff(i) − 1 ≤ e`, where `N_eff(i) = 2i` (`i ≤ h`) or `i + h`
    (`i > h`, a cruise Abort, §6.6), and `i = 0` finishes at once. Over every admitted leg of the drive the smallest
    `h` a cruise can have is `top_E = n₂` (the ramp from `v₀ = E_v`, which has `n₁ = 0`), so the smallest
    `N_eff(i)` is `i + min(i, top_E)`, and the largest index that can have finished is
    `i_max(e) = max(min(⌊(e + 1) ÷ 2⌋, top_E), e + 1 ⊖ top_E)`, `⊖` the saturating (unsigned) subtraction (review r10,
    finding 2: `e + 1 − top_E` is negative on an ordinary early restore);
  - its abort speed is `u_abort = d(i) ≤ W(i)`: an Abort-eligible ramp move (`i ≤ h`) is an **interior** move, so
    `0 ≤ d(i) ≤ W(i)` (§6.4; the middle move lies in the cruise, or past `h` in a ramp leg, where no Abort is accepted),
    and a cruise move may exceed `D_v` by one but is clamped to `D_v` (§5.3); and `W(i) ≤ v_E(i)`, **the `v₀ = E_v` ramp's speed, defined past
    its top as `v_E(i) = D_v` for `i ≥ top_E`** (review r9, finding 3: a cruise move is `D_v`; the `v₀ = E_v` ramp's
    speed bounds every ramp's tick by tick); so `cooldown_end − K ≤ T_abort(U(e))` with `U = E_v` when
    `i_max(e) = 0` and **`U = min(v_E(i_max(e)), D_v)`** otherwise (§5.3's formula; `v_E` in closed form, §6.4; round 9
    added one, which a 3,000 s cooldown turns into two extra ticks: the slow drive at `k_min + 1` allows
    `180,000 × 1,000 ÷ 120,000` = **1,500** ticks, attained at `L` = 1,056,000 s-units where `κ` = 1 and `d(1)` = 1,000;
    `v_E(1) + 1` gave 1,502).
  Golem: `N_min` = 2, so the bound is `T_abort(E_v)` = 1 at `K` = 391 (`1,500 ÷ 219,200,000` of 864 ticks rounds
  to 0; the legal end 392, the forged 391 + 864 refused) and `T_cool` from 392. **Review r8's slow drive** (`D` = 2 mm/s,
  `E` = 0, `A₁ = A₂` = 1 mm/s², cooldown 14.4 s): `v(i)` = 1,000 `i`, `h` = 32 at `L = 2²⁰`, so `N_min` = 64 and
  `top_E` = 120; `i_max` is 1 at `k_min + 1` and `k_min + 2` (an Abort at index 2 drops out at `k_min + 3` at the
  earliest), 2 at `k_min + 3`: the bound is 7 ticks at `k_min + 1` and `k_min + 2` (864 refused; **14 refused at
  `k_min + 2`**, admitted at `k_min + 3`), and `T_cool` only from `k_min + 63`. **A flat drive** (`D = E` = 1 mm/s,
  `A₁ = A₂` = 1 mm/s²): `top_E` = 1, `N_min` = 18, `v_E(i) = D_v` from `i` = 1, so the bound is `T_cool` from `k_min`
  (an Abort from `v₀ = E_v = D_v` already cools fully).
- **Transit, the cut:** `cut = 0`, or `1 ≤ cut ≤ index` (**an abort that has not happened yet is refused**: at
  `index = 1`, `cut = 3` fails) **and `cut − 1 < h + c`, the Abort's own predicate** (§6.6; review r5, finding 1:
  round 4 still required `2 (cut − 1) < N`, refusing the legal 10 Gm cuts at 1,800 and 2,840); `N_eff` follows (§6.6),
  and `index < N_eff` refuses `cut = 1` (its drop-out is immediate, §6.6). `wb = 0` without a cut; with one, `w` frozen
  at `Wc(cut − 1)` and `wb` the unwinding cursor for `index`.
- **Transit, progress:** `w` (and `wb`) equal their recomputation for `index` (one pass over at most `2¹⁷` ramp and
  braking ticks, the cruise in closed form); `travelled` follows; `0 ≤ remᵢ < length`; the ship's position satisfies
  `length (posᵢ − startᵢ) + remᵢ = deltaᵢ · travelled` exactly (256-bit); the ship's velocity equals
  `round_half_away(deltaᵢ u ÷ length)` for `u` the **effective** plan's displacement of tick `index` (`d(index)`
  without a cut, the mirrored ramp move after one, §6.6: the same `u` stage 4q used); its angular velocity is 0.
- **One predicate per rule** (review r5, sweep). Every restore check above that mirrors an execution rule evaluates
  that rule's own expression, not a paraphrase: the Abort's `index < h + c` on `cut − 1`; refusals 10, 11, 12 and 21 as
  §6.1–6.2 define them (21 on the exact `range2_s`); the spool and calibration bounds from §5's per-tick laws; `T_abort`
  with §5.3's clamp; `k_min` from the same spool, delay and step that stage 3q uses; the band of the stored sample's
  cosine with §5.2's own consequence (review r6, finding 7); codes 7–9, 18, 20 and the departure carry from the stored
  departure inputs, and `k_dep` from the leg's own requirement (review r8, finding 1); the early-cooldown bound from
  the asset's own `N_min` and ramp (review r8, finding 2). **Every bound is the actual drive's and the actual
  geometry's** (review r8, sweep): no restore check uses a fixed drive, a fixed leg length or the minimum requirement
  where the saved state determines a tighter one. What restore still cannot re-run, it range-checks and says so: 14's
  motion and history parts (the carried velocity's range, the final angular rate, the depth limit, epoch exhaustion;
  review r9, finding 4), `v0` (the departure velocity is not stored; `[0, E_v]`), and the sample's
  requirement and cosine (taken from a stage-1 pose that the end of the tick no longer shows).
- **The tests, by the policy's classes** (review r11, finding 5 and policy):
  - **closure:** every accepted state that looks malformed (a vacant pilot at epoch 1 on a Transit leg, a stored
    sample requirement above what the drive computes, a forged but well-formed Cooldown, an in-range alternative
    `v0`, a released seat in Transit, each Spooled, calibrating and Transit fixture at its bounds) is stepped one tick
    and its checkpoint restores again; the departure from an accepted Spooled state restores; the step never
    overflows or panics;
  - **historical inputs:** range- or consistency-checked only: `v0` = −1 and `E_v + 1` refused, and on the fixture
    `v0` = 1 (plan, displacements, pose and remainder unchanged, since `n₁` = 1 and `v(1) = E_v` either way) restores
    and supplies its stored exit speed at the arrival; an `origin_pos` whose carry no longer equals `start` refused,
    and one that still carries to it (the carry rounds) restores;
  - **ill-formed and derived fields, and the kept reachability checks:** each changed by one unit (and each
    relation) and refused, including `cut = index + 1`, `departure_tick = 0` with `K = u64::MAX`, **a forged early departure** (the route's leg
  with `departure_tick` = 390 = `k_min − 1` and `index`, position and remainder made consistent with it), a Spooling
  ship with `spool` 0 or `spool > K`, a Spooled ship at `K < spool_ticks`, a Cooldown at `K < k_min`, the 400-tick
  Idle Golem above with `spool` 1 and two steps of progress, **an eligible sample beyond the warning angle with
  progress kept**, an eligible in-band sample with `calibration` above `min(P + step, sample_requirement)` or below
  `min(step, sample_requirement)` (**review r7's drive on its first eligible tick with the full 1,000,000**, beside
  the legal 500,000, which restores; review r7, finding 1), a stalled or unavailable sample above `P`, a Cooldown at
  `K = k_min` with `cooldown_end − K` above `T_abort(E_v)` (the Golem's 391 + 864, beside the legal 392; review r7,
  finding 8), the slow drive's full cooldown at `k_min + 1` (review r8, finding 2), a finite-range leg departing before
  its `k_dep` (review r8, finding 1), and a ship in Transit with a non-zero actuation summary (review r6, finding 7); beside them, legal
  stalled, unavailable and obstructed samples that keep their progress (within `P`) restore; round trips after Target, a retarget, ClearTarget, Unspool,
  an Abort on the ramp and in the cruise, **the 10 Gm cuts at 1,800 and 2,840 checkpointed at the Abort's own tick
  (after its first braking move, `index` = `cut`)**, at the tick before it and at their last braking tick, the route's leg at its earliest departure (391), and a
  drop-out are each restore-equal to the uninterrupted run (above, §12).

## 9. Admission and engage-time bounds

**At session creation** (`Content::new`), per ship asset, from the quantum section's `normal` profile (PR 1 admits
the `spline` profile by the same rules; PR 3 uses it). A failure refuses the content with the ship, the profile and the
field named.

| Field | Admitted | Why |
|---|---|---|
| `drive_speed_mm_s` `D` | `1 ≤ D ≤ 2⁴⁶` | `D_v = 60,000 D < 2⁶²` |
| `engage_speed_mm_s` `E` | `0 ≤ E ≤ D` | stage two rises |
| `stage_one_accel_mm_s2`, `stage_two_accel_mm_s2` | `1 ≤ A ≤ 2⁴⁰` (in either order: a falling ramp is admitted) | `K · G(j)` below 2¹³⁶ and `H ≤ 2⁷³` (256-bit) |
| `n₁(v₀ = 0) + n₂` | `≤ 2¹⁶` ticks | the plan's pass and restore's check are bounded |
| `spool_up_us`, `cooldown_us`, `calibration_delay_us` | `0 ≤ t ≤ 2³²` µs | tick counts below 2²⁶; the abort cooldown's product below 2¹⁰⁰ |
| `calibration_rate` | finite, `> 0`, `rate_ppm ≤ 2⁴⁰`, and `round_half_away(rate_ppm × c_process ÷ (60 × 10⁶)) ≥ 1` | progress per tick below 2⁶⁰; every in-band tick advances (§5.2; review r3, finding 9) |
| `min_` / `max_calibration_requirement` | finite, `1 ≤ min_ppm ≤ max_ppm ≤ 2⁵⁰` | the requirement is never 0 (the published fraction divides by it) |
| `calibration_process_angle_limit`, `…warning…` | finite, `0 ≤ process ≤ warning ≤ 90` (and `process < 90` by the rate row) | `c_warning ≥ 0`: progress increments are never negative |
| `jump_range` | finite, `> 0`; `range2_s = ⌊(jumpRange × 3.6 × 10⁹)²⌋` exactly from the bits, unbounded at `jumpRange × 3.6 × 10⁹ ≥ 2⁸⁷` (§6.1; review r6, finding 6) | the requirement's divisor; refusal 21, exact in s-units (review r5, finding 9) |

Per destination (world section):

| Field | Admitted | Why |
|---|---|---|
| `arrival_radius_um` | `≥ 1`, `> obstruction_radius_um ≥ 0`, `≤ 2⁵⁰` | the arrival point is outside its own obstruction sphere; F3's sphere cap |
| every body ancestor `B` of the destination's frame (inclusive) | `|marker in B| + arrival radius + 1 m ≤ r_B` | §7.2's grid margin (the client's design rule, `sub_1455e3c30`, with F5's band); not a guarantee on chains with static rotated links, where §7.2's runtime check decides (review r6, finding 4) |
| `frame` | a content frame of the bundle | |

**Per asset, also at session creation** (review r8, finding 2): `N_min`, the plan's `N` for `v₀ = E_v` and `L = 2²⁰`
(one pass of at most 2¹⁶ ramp ticks), which restore's early-cooldown bound uses (§8.2).

Several destinations may share a frame (review r1, finding 11): refusal 7 uses the largest obstruction radius among
them, and the path test uses every one.

**At the Engage order** (refusal 13, nothing committed; review r1, finding 2):
- `S`, `M`, `A` and every **relevant** obstruction centre within `2⁶¹` µm of the route frame's origin per axis, so every
  difference is at most 2⁶² µm (attained at ±2⁶¹; `2⁶² × 3,600 < 2⁷⁴` s-units) per axis. **A sphere is relevant
  unless its distance to the segment's bounding box exceeds its radius** (review r15, finding 1: a remote destination
  with its centre at `2⁶¹ + 1` µm on the star frame's X axis, whose 1 km sphere cannot touch the route, must not turn
  `APPLIED` into 13; review r17, finding 1: comparing the sphere's own box with the segment's box is not enough). On
  §6.2's rounded µm points, in `i128`: per axis the gap `gᵢ = max(0, min(S_i, A_i) − C_i, C_i − max(S_i, A_i))`; the
  sphere is discarded at once when some `gᵢ > r` (the per-axis early-out), and otherwise when `Σ gᵢ² > r²`, the sum in
  `u128` (each surviving `gᵢ ≤ r ≤ 2⁵⁰`, so the sum is at most `3 · 2¹⁰⁰`). The segment lies inside its box, so a
  discarded sphere can neither come within `r` of it nor contain `A`; §6.2's tests skip it too, and restore discards
  exactly the same spheres. Gated in both forms: the axial remote destination above, and **a diagonal one**: a segment
  parallel to Z at `x = 2⁶¹` µm, `y = 0`, and a 1 km sphere halfway along it with its centre 800 m farther out on both
  X and Y, whose own box overlaps the segment's on every axis but whose distance to it is 1,131.37 m (`Σ gᵢ²` =
  1.28 × 10¹⁸ µm² > 10¹⁸ µm², an 800 m gap being 800,000,000 µm): discarded, so the leg is not refused 13. The rounding of a remote centre to µm is done in `i128` (centres lie in F4's range, below 2⁸⁶ s-units);
- `L ≥ 2²⁰` s-units (§6.1; review r2, finding 4);
- `max |Δᵢ| · (W_max + 1) ≤ 2¹²⁶`, formed with `u128::checked_mul` (review r3, finding 3: the operands reach 2⁷⁴ and
  2⁶², so the product itself can exceed `u128`): an overflow **is** refusal 13, and otherwise the comparison decides.
  `W_max + 1` bounds every displacement and `v₀` (§6.4), so neither the progress step nor the exit velocity can
  overflow. A case whose exact product exceeds 2¹²⁸ is refused and leaves the ship untouched (§12);
- **`N = 2h + c < 2³²`**, computed in `u128` before any narrowing (so `c`, `index` and `cut` fit `u32`); a
  slow drive on a long route is refused here, not wrapped. The slowest admitted drive (`D` = 1 mm/s) covers at most
  about 72 km in `2³²` ticks (2.27 years);
- **`k₀ + N − 1 + T_max < 2⁶⁴`**, computed in `u128`, `T_max` the larger of `T_cool` and the longest `T_abort`, which
  is `T_cool` because §5.3 clamps `u_abort` to `D_v` before rounding (review r5, finding 2: without the clamp the flat
  drive's Abort at its middle move ends one tick early but cools 4 ticks longer, and overflowed this bound by 3): every
  tick the leg and its cooldown can reach is representable.
- **No check is made on a product before it is formed** (review r3, sweep): the radius test, the range test, the
  obstruction predicate and restore's position check form their products in 256 bits; `K G(j)` and `L · Wc(n)` are
  256-bit `mul_div`s; the progress bound is a checked product; `N`, the tick sum and `c` are formed in `u128` and only
  then compared and narrowed.

The route passes with room: its coordinates are below 2⁵⁴ µm, its product below 2¹¹⁸, and `N` = 1,158.

**Tick and counter arithmetic** (review r2, finding 7 and sweep). Every sum or difference of ticks and counters in this
brief, and why it cannot overflow:

| Expression | Where | Why it is safe |
|---|---|---|
| `k − target_tick ≥ delay_ticks` | §5.2 | a difference with `k ≥ target_tick`; no sum is formed, so a Target at any tick, up to the last, is safe |
| `spool + 1` | §5.1 | `spool < spool_ticks < 2²⁶` |
| `calibration + step`, then the cap | §5.2 | `calibration ≤ 2⁵⁰`, `step < 2⁶⁰`, in `u64` |
| `index + 1`, `cut = index + 1`, `N_eff = 2i` or `i + h` | §6.5, §6.6 | `index < N < 2³²`, `N_eff ≤ N` |
| `w + W(n)`, `wb − W(n)` | §6.5, §6.6 | `0 ≤ wb ≤ w ≤ T < 2⁷⁷` |
| `k₀ + N_eff − 1` (`arrival_tick`) and `cooldown_end = k + T` | §4.3, §5.3, §8.1 | the Engage bound `k₀ + N − 1 + T_max < 2⁶⁴`, with `N_eff ≤ N` and `T ≤ T_max` for every way a leg ends (arrival, refused arrival, drop-out, the `index = 0` drop-out at `k₀`) |
| `K − departure_tick + 1` | §8.2 restore | checked after `k_min ≤ departure_tick ≤ K`, `k_min ≥ 2` (review r3, finding 7; review r5, finding 7) |
| `k_min = 1 + max(spool_ticks, delay_ticks + n_cal)`, `k_dep` likewise from `R_dep`, `e = K − k_min`, `K − spool + 1` | §8.2 restore | `spool_ticks`, `delay_ticks < 2²⁶`, `n_cal ≤ 2⁵⁰` (`min_ppm ≤ 2⁵⁰`, `step_max ≥ 1`); the difference after `spool ≤ K` |
| `min(u_abort, D_v)` × the cooldown product | §5.3 | clamped before the product, which stays below 2¹⁰⁰ (review r5, finding 2) |
| the event watermark `+` a tick's events | §8.1 | the counter exhaustion policy checks `watermark + n × UC_EVENTS_PER_TICK_MAX` (196,992 a tick) before the call; the validator accepts any `u64` watermark (review r4, findings 2–3; review r14) |
| `2 · index`, `N + 1 − n`, `index < h + c`, the mirrored tick | §6.4, §6.6, §8 | evaluated in `u64`, operands below 2³³ (review r4, finding 5) |
| `cooldown_end − K`, `K − target_tick − delay_ticks + 1` | §8.2 restore | differences after `K < cooldown_end`, `K − target_tick ≥ delay_ticks` are checked |
| the host's `tick + 1` | F1 | unchanged (checked there) |
| every counter a call advances (tick, watermark, serial, a bound registrar's final tick) | §8.1 | the counter exhaustion policy: checked for the whole call before any mutation, in `u128`; a refusal makes the session terminal (review r14) |
| `uc_schedule`'s `next_tick = sealed_tick + 1` | §8.1 (F1's query) | `checked_add`; at `u64::MAX` the result is `next_tick = 0`, "none" (review r11, finding 7) |

## 10. Rounding rows added to F4's and F5's tables

| # | Operation | When | Rounding | Bound |
|---|---|---|---|---|
| F6-1 | `v₀ = (Rᵀu)ₓ`, clamped to `[0, E_v]` | Engage | F4 row 6 | `≤ E_v < 2⁶²` |
| F6-2 | `n₁ = ⌈(E_v − v₀) ÷ a₁⌉`; the last stage-one tick the exact remainder | Engage | ceiling; exact | `n₁ ≤ 2¹⁶` |
| F6-3 | `n₂ = max(1, 120 (D − E) ÷ (A₁ + A₂))` | Engage (and admission) | half away | `≤ 2¹⁶` |
| F6-4 | stage-two speeds `v(n₁ + j) = E_v + K G(j) ÷ H` (cumulative; accelerations are differences) | Engage, then per ramp and braking tick | half away, once per speed | `K G(j) < 2¹³⁶`, `H < 2⁷³` (256-bit) |
| F6-5 | the law's leg: `h` (exact search), `c = ⌈(L − 2P(top)) ÷ D_v⌉`; positions `Z(n) = ⌊L Wc(n) ÷ T⌋`, mirrored in the second half | Engage; per transit tick | exact search; ceiling; floor (256-bit) | `N < 2³²`; `L Wc < 2¹⁵³` |
| F6-6 | the radius test and the range test exact (256-bit; the range against `range2_s`, review r5, finding 9); `A = M + R d′ ÷ ρ` with the shift `σ` and the floor root `ρ`; `L` by the shift `τ` and a floor root; the obstruction predicate on µm points | Engage | exact; half away; floor; half away to µm | `|A − A*| ≤ 10` s-units, so `|A − M| ≤ R + 10`; `| |Δ| − L | < 2^τ (1 + √3)`, relative `< 2⁻²⁰` for `L ≥ 2²⁰`; `R d′ < 2¹²⁴`; **before** §9's coordinate check (the radius and range tests): `Σ dᵢ² < 3 · 2¹⁷² < 2¹⁷⁴`, `R² < 2¹²⁴`, `range2_s < 2¹⁷⁴` (256-bit; review r7, finding 11: a 2⁴⁶ m separation alone squares above 2¹⁵⁵); **after** it: `L`'s shifted squares `≤ 3 · 2¹²⁴` (`u128`; inclusive, attainable; review r8, finding 7), `σ`'s likewise, the obstruction predicate's µm squares `≤ 3 · 2¹²⁴ < 2¹²⁶` and their products `< 2²⁵²` (256-bit) |
| F6-7 | progress: `⌊(Δᵢ u + remᵢ) ÷ L⌋`, Euclidean remainder | each transit tick | floor (exact at `L`) | `< 2¹²⁷` |
| F6-8 | the transit velocity `Δᵢ u ÷ L`; the exit velocity `v₀ Δᵢ ÷ L` | each transit tick; arrival, drop-out | half away | `< 2¹²⁶` |
| F6-9 | the arrival reframe: positions and orientation by F4 row 9; velocity by `rotate_t` per link, no cross term | arrival | F4 rows 6, 9 | F4's link bounds |
| F6-10 | ticks from µs: `t × 60 ÷ 10⁶`, at least 1 for spool and cooldown | admission | half away | `< 2²⁶` ticks |
| F6-11 | the f32 fields → ppm (`rate`, `min`, `max`); the angle limits → `round(10⁶ cos(θ π ÷ 180))` | admission | half away from the exact f32 value; binary64 `libm::cos` once, then half away | §9 |
| F6-12 | `cos_ppm = clamp(10⁶ (f · w′) ÷ (2³⁰ ⌊√Σw′²⌋), ±10⁶)`, `w′ = w >> σ_w` | stage 3q; Engage | arithmetic shift; floor square root; half away; clamp | `< 2¹¹²` |
| F6-13 | the requirement: `distance_m = (⌊√Σw′²⌋ · 2^σ_w) ÷ 3_600_000_000.0`, `ratio = clamp(distance_m ÷ range)`, then `requirement = min_ppm + round_half_away((max_ppm − min_ppm) × ratio)`, **the addition in integers after the rounding** (review r12, finding 1) | stage 3q; Engage; restore; the oracle | binary64 for the distance, the ratio and the product, in the written order; half away once, on the increment; then an exact integer sum | `[min_ppm, max_ppm]` |
| F6-14 | calibration step `rate_ppm cos_ppm ÷ (60 × 10⁶)`; `T_abort` from `min(u_abort, D_v)` (clamped before rounding) | stage 3q; the leg's end | half away | `< 2⁶⁰`; `< 2¹⁰⁰`, `T_abort ≤ T_cool` |
| F6-15 | publication: `travelled_mm`, `length_mm` (floor), `speed_mm_s` (half away), `calibration_ppm` (floor, capped) | each publication | as stated | |

## 11. Determinism

Everything that enters state is an exact integer. The two `f64` paths are admission-time cosines (F6-11) and the
calibration requirement (F6-13); each is binary64 `+ − × ÷` and `libm::cos` in a written order, rounded once into an
integer, under F4's and F5's contract (no FMA, SSE2 on both targets, pure-Rust `libm`). The plan is a function of
integers; the progress step is integer arithmetic with an exact invariant; the radius, range and obstruction tests
are exact 256-bit comparisons; the departure and arrival use F4's and F5's link algebra.

**256-bit helpers** (`flight/num.rs`'s `I256`, extended and tested on their own): the product of two `i128`, the sum,
the comparison, the remainder check of §8.2, and **one division routine** `mul_div(a, b, d, rounding)`: the 256-bit
product of two non-negative `u128` divided by a positive `u128`, exactly (long division on 64-bit limbs), rounded half
away (the stage-two speeds, row F6-4, quotient below 2⁶³) or floored (the positions `Z`, row F6-5, quotient below
2⁷⁶). No 256-bit square root is needed (§6.1 shifts instead). Stage 4q uses at most three of these divisions a
transit tick (two speeds and one position, for a stage-two move); a whole transit tick uses at most six, on the last
tick of a cut ramp leg, where stage 6 also reconstructs the abort speed from the stored `w` (code review r7).

**Witnesses** (`scripts/check_determinism.ps1`, a `uc-conformance` line each): the plan's `(n₁, n₂, h, c, N, T)`, its
emitted peak and the arrival position for the legs of §6.4's table on the synthetic profiles; the radius construction's
`A` for an axis, a diagonal, a 1 µm radius and a `σ > 0` case; the cosine limits for the three route drives' angles;
`cos_ppm` at 0°, 5°, 8°, 90°, 180° and one s-unit off-axis at 2⁸⁵ (within F4's span of 86 bits; round 5's 2⁸⁶ is not a
distance two admitted positions can have; review r6, sweep); the requirement's integer sum on review r12's witness (`min` 1,000,000,000, `max` 1,000,000,064, range
64,000,000 m, 0.49 m: 10¹⁵ ppm, not 10¹⁵ + 1); the requirement at `jump_range` = the Golem's bits `0x7f7ffffd`, `f32::MAX`,
1 m and a distance equal to it; `range2_s` for `0x7f7ffffd` and `f32::MAX` (both unbounded), 1,000 km ((3.6 × 10¹⁵)² =
1.296 × 10³¹) and the smallest subnormal (0); `T_abort` for review r5's flat drive (216,000, not 216,004); `k_min` for
the three route drives; the obstruction
predicate at its boundary cases (§12); every corpus case's quantum event lines.

## 12. Tests and exit checks

### PR 1

- **`uc-pack`:** the quantum section round-trips; refusals: a non-finite f32 field, trailing bytes, an unknown schema;
  a bundle whose ship lacks it is refused under the new requirements (`UC_INCOMPATIBLE`), and an older pack with kind 3
  only is refused (F0's test). **The historical world wire** (review r10, finding 6): for world schemas 1 and 2,
  pre-PR-1 bytes containing a destination (written at `b3f1d64`, committed as synthetic binary fixtures) decode
  exactly (the old destination layout, no flag) and re-encode byte for byte; schema 3 round-trips with the flag; the
  rules' refusal of a schema-2 world at session creation is a separate test (`uc-rules`), on the same bytes.
  **Array order** (review r3, finding 14): a section written with five distinguishable
  heat values and eleven distinguishable effect values decodes each at its §3 index; the archive test finds the LIVE
  `QuantumDriveHeatParams` declaration order `preRampUp, rampUp, inFlight, rampDown, postRampDown` at indices 0–4.
- **Archive test** (`cargo test -p scviewer-core --test quantum_data -- --ignored`): for the Golem, C2 and Gladius,
  every field of both profiles and the top-level leaves equals the record (the f32 bits exactly; F2's converted fields
  equal `Flight::quantum`'s); the inventory checked both ways against `scviewer schema SCItemQuantumDriveParams` and
  `SQuantumDriveParams`; prints the Golem table of §1. Equal section digests on both targets (decode and re-encode).
- **Admission** (`uc-rules`): each bound of §9 at its edge (admitted) and one past it (refused, naming the field):
  `n₁ + n₂` at 2¹⁶ and 2¹⁶ + 1; `min_ppm` 0 refused and 1 admitted; `maxCalibrationRequirement` 1,125,899,904 admitted and the next f32,
  1,125,900,032, refused (above 2⁵⁰ ppm; review r7, finding 10); a warning angle of 90° admitted and the next f32
  refused; **the calibration rate** (review r3, finding 9): at the Golem's `c_process`, the smallest `rate_ppm` whose
  in-band step rounds to 1 admitted and the next lower refused (the record value 0.00001, `rate_ppm` 10, refused);
  `θ_p = 90°` refused by the same rule; a destination with `arrival = obstruction` refused; a body destination whose
  `|marker| + arrival + 1 m` reaches one µm beyond its grid refused, at the grid admitted (a planet destination at
  equality); **a moon's destination at equality of the moon's margin** admitted and one µm beyond refused, with the
  planet's check asserted to keep at least F5's `h` of clearance (review r6, finding 5: equality against both grids
  is impossible, since F5's layout already requires `|c| + r_moon + h ≤ r_planet`, so the moon-origin marker's
  `arrival + h = r_moon` leaves the planet's check `h` to spare); **F5's moon-to-planet layout bound** at equality
  admitted and one µm beyond refused, tested on its own (`content.rs` `body_layout`); two destinations on one body
  frame admitted.
- **Fixture agreement** (review r18, finding 1): every ship of every built-in bundle has equal kind-3 and kind-6
  overlapping fields (the Golem's spline speed 500,000,000 mm/s in both); a synthetic content whose kind 3 differs is
  run by its kind 6.
- **Regression.** Every existing test and corpus case passes with the re-written fixtures; the corpus goldens change
  only by the bundle digests (reviewed as such).
- **The scenario verifier** (review r5, finding 3; §3.2): `scenario-verify` requires `vehicle, flight, quantum` under
  the vehicle's record name; a vehicle pack without its quantum section, with a quantum section under another id, and
  with two quantum sections are each refused (`scenario_verify_tests.rs`); the pre-PR-1 two-section pack is refused
  too.
- **Prep.** `c2_hangar`, `golem_showcase` and `phase1_route` re-prepped (the prep step runs the amended
  `scenario-verify` on each candidate before publishing it) and deep-checked (`scenario-verify` on the published
  record).

### PR 2

**The route fixture and the corpus world** (review r5, finding 10). The built-in world corpus loads
`uc-pack/fixtures/body.json` (`ucsim::toy::world_encoded`, selected by `toy::built_in`), which has a spinning body, a
city and a hangar but no destination; F3's `world.json` has the planet, L1, the station and one destination, but no
moon and no city, and F3's own tests index its frames. Neither is edited for F6's cases. PR 2 adds:
- **`uc-pack/fixtures/route.json`**, the quantum route fixture (review r6, findings 1, 3 and 5). It keeps
  `world.json`'s frames in order and their environment bindings (`env/station.socpak`, `env/hangar.socpak`) and
  landing area, with **one placement replaced by an axial synthetic one** so that the fixture's leg is exact (round 5
  kept the station's sourced translation and rotation, which put its pivot 1,289,044,655.1552 m from the planet on
  all three axes, so no spawn gave Appendix B's integer length):
  - the **station** frame: identity orientation, translation (−3,998,890 m, 0, 0) in L1 (L1 at 11,565,411,328 m and the
    planet at 12,850,457,093 m on the star frame's +X, both identity, as in `world.json`), so its pivot is exactly
    1,289,044,655 m from the planet's centre on −X; provenance **Declared** (a synthetic placement); the hangar keeps
    its link to the station;
  - appended after them: a **city** on the planet at (0, 0, 1,000.866 km) (as `body.json`'s), and a **moon** body
    frame below the planet at (0, 0, −1,250 km) (on the spin axis, so it does not move in the star frame), with its
    own spin, a grid of 300 km and F5's layout satisfied (1,250 + 300 km + 1 m ≤ 2,000 km); it is 1,632.5 km from every
    point of the planet's 1,050 km equatorial circle, so the station leg's arrival point (in the equatorial plane at
    every spin phase) is in no child grid, and the city side (+Z) is clear of it;
  - the destinations: the station (marker at its origin, arrival 24 km, obstruction 8 km), the planet (arrival
    1,050 km, obstruction 1,008.9 km), the moon (marker at its origin, arrival 150 km, obstruction 50 km) and the city
    (`on_parent_surface` true; the others false); and, appended last so no ordinal moves, **a remote destination**
    (review r15, finding 1): a static frame on the star frame's X axis at `2⁶¹ + 1` µm, its destination at its origin
    with obstruction 1 km and arrival 2 km;
  - **the spawn**: the Golem in the station frame at (+1,000 m, 0, 0) with identity orientation (body +X toward the
    planet, so `cos_ppm` = 10⁶), at rest. Then `S` is 1,289,043,655 m from the planet on −X, `d` is axial, `A` is
    the planet's centre − 1,050 km on X exactly, and `L` = **1,287,993,655 m** exactly (`σ = τ = 1`, both shifts
    exact): Appendix B's fixture row, recomputed from these transforms;
  - test-only variants built in code: the margin cases (a planet destination at equality, the moon destination at its
    own margin, F5's layout at equality; below) and the static rotated chain of §7.2.
- **`ucsim::toy::route_encoded()`**, `route_digest()` and `route_content()`, assembled as F3's `world_frames_tests.rs`
  assembles `world.json`'s bundle (review r6, finding 1: the toy bundle's single `platform` environment satisfies
  none of the world's bindings, so `Content::new` would refuse it): the Golem ship's `vehicle`, `flight` and `quantum`
  sections (PR 1's; vehicle ordinal 0, the route witness's ship), **a second ship, ordinal 1, whose quantum section is
  the Golem's with `calibration_delay_us` = 0** (review r7, finding 6: with only the Golem's 90-tick delay no corpus
  case can lose calibration on a retarget and take its first new step in the same tick; its `k_min` is
  1 + max(318, 0 + 300) = 319), **a third ship, ordinal 2, the Golem's drive with `jumpRange` = 1,000 km** (f32
  1,000,000; review r9, sweep: refusal 21 and the finite-range departure cannot come from the unbounded route drives),
  `env/station.socpak` (the platform fixture), `env/hangar.socpak` (the platform fixture with the
  landing area's `Pad` pose `interior/0:a1/pad-guid`), then the route fixture's world section; and `toy::built_in`
  resolving that digest, so the corpus cases below name it as their `pack`. **Gated** through the normal paths: the
  content passes `Content::new` against `Requirements::rules()`; a session is created on `route_digest()` through
  `uc_create`; and `quantum-leg` replays on it through the corpus runner, under both models;
- the departure and arrival tests below run on the same fixture.

**Placement: only witnesses the system can produce** (review r6, sweep). `UC_CREATE` places a ship at whole
millimetres, so a test that needs an s-unit position (the range boundary ±1 s-unit, review r5's flat drive at
`L` = 3,959,999 s-units, review r2's short diagonal, the longest leg) starts from a **restored** state in which the ship
is at rest at that position, Idle or Spooled with a consistent sample: every s-unit position is reachable on F4's
lattice (a velocity of `n` v-units moves `n` s-units a tick), and restore validates the state like any other. It then
runs the orders through the rules; only the malformed-checkpoint tests hand restore a state the rules could not reach,
and they expect the refusal. Predicate tests (the radius, range and obstruction predicates on their own) call the
predicate directly and say so. No test edits a publication or a quantum state after restore. Corpus cases place
ships by `UC_CREATE` only (their restores are their own checkpoints), so every corpus witness is a millimetre placement.

**The frozen baselines** (review r5, finding 10). F5's gate (`uc-conformance/src/rebaseline.rs`) decodes each tick's
registry encoding with the current decoder, normalises the model tags, **re-encodes with the current encoder** and
compares against frozen encoding-3 hashes; it also indexes the frozen files by every corpus case outside F5's list of
new cases. Encoding 4 breaks both. PR 2 therefore:
- adds a **test-only encoding-3 projection** (`uc_rules::encoding::project_v3`, `#[cfg(any(test, feature =
  "rebaseline"))]`): it decodes an encoding-4 registry, **asserts every ship's quantum state is the created one** (Idle,
  every field 0, no leg) and writes the encoding-3 layout without it; any field PR 2 adds to the witness row (`Tick`) is
  removed the same way, after the same assertion, before `rest` is formed. F5's comparison becomes: project to
  encoding 3, then normalise the tags, then hash, against the same frozen files, unchanged;
- classifies **F6's cases explicitly**: `NEW_IN_F6` lists every `quantum-*` case of the corpus below; the gate asserts
  each is in the corpus and absent from every frozen file, and that every other case is compared (no case is skipped
  by not being found);
- **freezes PR 1's merged run** (encoding 3; `corpus/baselines/f6-pr1-reference.json` and `-substitute.json`, made with
  the existing `freeze_a_witness_file` tool from PR 1's `expected.json` files): every case outside `NEW_IN_F6`, F5
  PR 2's cases included, equals it byte for byte after the projection (no tag change), under both models. So PR 2
  changes no earlier witness except by adding the quantum state.
- §15 records the amendment to WP-F5 §5.2's re-baseline.
- *Amended by WP-F8 PR 2 (#107; WP-F8 §10, §14):* the registry is encoding 5, and the frozen comparisons take two
  separate paths, each decoding encoding 5 itself: merged WP-F8 PR 1's baselines are compared through
  `uc_rules::encoding::project_v4` alone (it asserts F8's rows are the created ones: no walker, every sparse list
  empty, and writes encoding 4); the older baselines through `project_v3`, which makes the same assertion itself and
  writes encoding 3 (it does not take `project_v4`'s output). F8's cases are classified in `rebaseline.rs` (`NEW_IN_F8`, the fifteen
  `walk-*` cases; `CHANGED_BY_F8`, empty), and merged WP-F8 PR 1 is frozen as
  `corpus/baselines/f8-pr1-reference.json` and `f8-pr1-substitute.json`: every case outside the two lists equals it
  byte for byte after the projection, under both flight models.

**The state machine.**
- Every row of §4.3, with every field it sets checked (and every field it keeps); every refusal of §4.4, each with its
  receipt (`APPLIED` result 0, `DENIED` with the tagged code, `STALE`) and the unchanged state; orders by a stale
  pilot tuple; `UC_BAD_COMMAND` admissions; **generic subjects** (review r3, finding 13): a quantum order to an id never
  created and to a body is `DENIED` with result 0, to a destroyed incarnation `STALE` with result 0.
- **No event is counted without its effect** (review r5, findings 5 and 12; review r6, finding 2; sweep), checked
  where the effect is observable, because later stages of the same tick and later commands of the same batch change the
  state an event left (on the fixture the departure's stage 4q has already moved the ship 89,845,687,386 s-units, about
  24.96 m, by the departure tick's publication):
  - **at the emitting stage** (rules tests in `uc-rules`): the world state right after the rules call that emitted the
    event: for a stage-1 event, after that command's `World::apply`, before the batch's later commands and before
    `World::advance`; for a stage-3q or stage-6 event, after `World::advance` (nothing later in the tick changes a
    ship's quantum fields, and stage 6 is last):

    | Event | Emitted at | Asserted at the emitting stage |
    |---|---|---|
    | `QT_SPOOLED` | 3q | Spooled, `spool = spool_ticks` |
    | `QT_CALIBRATED` | 3q | `calibration ≥` this stage 3q's requirement (the stored sample's), below it before the step |
    | `QT_CALIBRATION_LOST` | 1 (Target, ClearTarget, Unspool) or 3q (a reset) | `calibration` 0, non-zero before |
    | `QT_DEPARTED` | 1 | Transit, `index` 0, the ship in `F` at `S` with zero angular velocity and zero actuation, epochs +1 when its frame was not `F`, unchanged when it was; the leg's identity and plan |
    | `QT_ABORTED` | 1 | at `index > 0`: `cut = index + 1` after that `World::apply` (the leg survives); at `index = 0` the **same** `World::apply` also emits `QT_DROPPED` and clears the leg, so its caller asserts the order (`QT_ABORTED`, `QT_DROPPED`), Cooldown with `T_abort` from `v₀`, the settled mark and the ship at `S`, never `cut = 1` (review r7, finding 5) |
    | `QT_DROPPED` | 1 (an `index = 0` Abort) or 6 | Cooldown with `T_abort` or `T_cool`; the ship in `F` at the drop-out point (`S` at `index = 0`, the mirror's end after a cut, `A` for a refused arrival), epochs unchanged; settled for the rest of the tick when emitted at stage 1 |
    | `QT_ARRIVED` | 6 | the ship in `G` (§7.2) at `A` carried into `G`, epochs +1 exactly when `G ≠ F`, the exit velocity, Cooldown with `cooldown_end = k + T_cool` |
    | `QT_READY` | 3q | Idle, every quantum field 0 |
  - **in the corpus and the bot** (publications only): the tick's **ordered** quantum events, and the tick's **final**
    state, which must be the composition of the batch's commands in log order and stages 2–6. Examples, each a test:
    an Engage alone publishes `QT_DEPARTED` and Transit at `index` 1, the ship at `S` plus its first move (`Z(1)` along
    the route), the epochs advanced; Engage then Abort at `index = 0` publishes `QT_DEPARTED`, `QT_ABORTED`,
    `QT_DROPPED` and Cooldown at `S`; Engage, Abort, Destroy publishes those three and the Destroy's receipt, and **no
    row** for that incarnation (its tombstone instead); an Abort whose `N_eff = i + 1` (`i = 1`, or a cruise Abort on a
    leg with `h = 1`; review r8, finding 3) publishes `QT_ABORTED` and `QT_DROPPED` in one tick (stages 1 and 6) and
    Cooldown at the drop-out point, the cut never visible (the leg is cleared); a retarget with a zero delay, eligible and aligned, publishes `QT_CALIBRATION_LOST` and that tick's first step. The arrival's
    frame, epoch and position assertions stay on the **arrival publication** (stage 6 is the tick's last), with the
    destination and the predicted `arrival_tick` on the last Transit publication (§8.1).
- **Refusal receipts across a checkpoint** (r1 finding 5; r2 finding 6; r3 finding 13): for each code 1–21, a
  checkpoint right after the refusal restores, and the lane's receipt recovered by `uc_lane_receipt` after a resync
  equals the published one; so do the generic `DENIED` and `STALE` receipts. The validator, which checks the
  representation only, refuses an untagged non-zero `DENIED` result, a high word other than 21, a code of 0 or 22, and
  a tagged value on a `STALE`, `GRANTED`, `RELEASED` or `CANCELLED` receipt, or on an `APPLIED` receipt that is not a
  valid create, and a tagged `DENIED` on lane 0 or with generation 0 (review r6, finding 10); it **accepts** an applied create whose requested id is `(21 << 32) | 1`. That only `UC_QUANTUM` writes
  the tag is tested at execution (every other command kind's `DENIED` receipt has result 0).
- **The batch** (review r3, finding 6 and sweep), each sequence in one tick's stage 1, checked against §4.4's list:
  Spool then Engage; Target then Engage; Engage then Thrust and Engage then Reframe (`DENIED`); Engage, Abort, Thrust
  and Engage, Abort, Reframe (the settled ship: `DENIED`, published at `S` with the exit velocity in `F`); Engage,
  Abort, Target (4); Engage, Abort, Destroy, Create of the same id (the new incarnation Idle, not settled, stepped by
  stages 2–6 that tick). **Fences and destruction** (review r4, finding 9): after a station-to-star departure in the
  batch, Thrust, Reframe and Destroy carrying the pre-departure fence are `STALE`, and with the current fence Thrust
  and Reframe are `DENIED`; Destroy of the transiting ship while it carries a passenger is `DENIED` by F1's rule, and of
  an empty one succeeds, a Create of the same id then starting Idle. **The pilot handoff** (review r8, finding 6), where each
  session can produce it: in an **unbound replay**, a handoff from actor A to actor B during a leg (`UC_PILOT` with a
  new epoch) leaves the leg running, B's Abort is `APPLIED` and A's is `STALE`, both receipts checked; through the
  **bound ABI**, a `UC_QUANTUM` naming another actor is refused at admission (`UC_BAD_COMMAND`), and the configured
  actor's release and reacquisition during a leg gives it a new epoch: its Abort under the old epoch is `STALE`, under
  the new one `APPLIED`.
- Spool: 318 ticks for the Golem; Unspool resets calibration; Spool refused in Cooldown and Transit.
- **Calibration** (a ship turned in place by a scripted angular velocity): progress at 0° and at 5° (300 and 302
  ticks); a stall between 5° and 8° (progress constant); a reset beyond 8° and at 120° (`QT_CALIBRATION_LOST`; never a
  negative increment); the delay (no progress before `target_tick + 90`); no progress inside an obstruction sphere; a
  retarget and ClearTarget reset; `QT_CALIBRATED` on reaching the requirement from below, again after a rise of the
  requirement is made up.
- **During spooling** (review r3, finding 15): the fixture's Golem calibrates during its spool and is calibrated at 390
  (not 618); the corpus departure at 391 depends on it.
- **Stage-3q event order** (review r10, finding 7): Target at tick 1 and Spool at tick 73 on the route fixture end the
  spool (its 318th tick) and the calibration (its 300th step) both at tick 390; that tick's events are `QT_SPOOLED`
  then `QT_CALIBRATED`, in that order, on both targets (a corpus line in `quantum-calibration` and a rules test).
- **The route-frame geometry** (review r16, finding 1): Astra's witness (above, §5.2), gated at three points: **at
  sampling** its `cos_ppm` is about −10⁶ in `F` (beyond the warning angle: progress reset, never advancing); **at Engage**
  a ship restored Spooled with full progress and that pose is refused 18 (recomputed in `F`); **on restore** a Transit leg
  with that origin pose is refused by the re-run of 18. The fixture's axial legs are unchanged (identity links).
  **And its distance** (review r17, finding 2: the angle alone cannot detect a requirement still computed from the
  down-carried marker, since an unbounded drive gives `min_ppm` either way): the same frame and marker with a Golem
  whose `jumpRange` is 1,000 m and an arrival radius of 0.1 m. The route-frame separation is 744.058059519 m (the
  down-carried one was 1 m), so the sampled requirement is **8,720,290,298**, not 5,005,000,000. Faced along the route
  (toward `M` in `F`), a ship restored Spooled with progress between those values (8,700,000,000) is refused **3** at
  Engage, and with 8,720,290,298 departs. Restore's `k_dep` uses the same geometry: `⌈8,720,290,298 ÷ 16,666,667⌉` = 524,
  so `k_dep` = 1 + max(318, 90 + 524) = **615** (the down-carried distance would give 392); a leg from that origin pose
  departing at 614 is refused and at 615 admitted.
- **A failed carry** (review r3, finding 8; review r17, finding 3): a targeted ship carried in another ship's frame,
  whose carrier moves so that the **ship's** upward position crosses F4's range boundary at a link on its walk to the
  route frame: the sample is unavailable (bit 2, requirement and cosine 0), its progress is unchanged and no event is
  emitted, Engage is refused 20, the publication shows bit 6, and a checkpoint there restores; when the carrier moves
  the ship's upward position back in range, the next tick samples again. **Paired with an in-range carry that F4's
  motion carry would refuse** (review r13, finding 1; review r17, finding 3: since review r16 the marker is only walked
  up, so the ship must be the point that crosses the spinning link): the **ship** 10¹² m off the spin axis in a
  spinning planet's frame (its position fits; the rate–offset product exceeds 2⁹², so F5's exit step is refused and it
  stays there), the marker in the planet's parent frame: an **available** sample on both targets (the positions-only
  walk up; `World::carry_position` would refuse it), and once aligned and calibrated its Engage is refused **14** by the
  full departure reframe's link check, not 20. **And the intermediate range** (review r14, finding 4): a ship in a carrier inside
  a second carrier with opposing translations, whose position is just beyond F4's `MAX` at the first ancestor and back
  in range at its nearest body: the sample is unavailable (bit 2), its progress preserved, and Engage refused 20
  (checking only the final point would have published an available sample).
- **Engage's current checks** (finding 6; review r4, finding 13): a calibrated ship that drifts to 6° is refused 18, and
  departs once back within 5° (progress kept); F4 has no stage-1 turn command, so a ship turned by an angular demand on
  tick `k − 1` and engaging at `k` is checked against the pose that turn left, and `Thrust, Engage` against
  `Engage, Thrust` in one batch shows the order: the first departs with the thrust's forward speed as `v₀`, the second
  with the earlier `v₀` and its Thrust `DENIED`; a requirement raised above the progress by flying away (a synthetic
  1 m `jump_range`) is refused 3.
- The requirement equals `min_ppm` for the Golem's range (bits `0x7f7ffffd`) and for the synthetic `f32::MAX`
  witness; for a synthetic 1,000 km range it is unsaturated at 500 km (the midpoint of `min_ppm` and `max_ppm`, review
  r4, finding 12) and `max_ppm` at 1,000 km and beyond; one metre converts to 1 m, not 10¹⁸ (the single division by
  `3_600_000_000.0`).
- **The range** (review r3, finding 15; review r4, finding 12): a synthetic Golem whose `jumpRange` is 1,000 km is
  refused 21 from Green Glade toward Hurston (1,289,045 km); toward a station destination (arrival radius 24 km) it is
  admitted from 999 km from the marker and refused from 1,001 km; **at the boundary, exactly** (review r5, finding 9):
  on an axis through that marker, `|d|` = 3.6 × 10¹⁵ − 1 and 3.6 × 10¹⁵ s-units admitted, 3.6 × 10¹⁵ + 1 refused, as
  the predicate on its own, at Engage (the ±1 ships placed by "Placement" above; the exact boundary also by Create,
  1,000,000,000 mm) and on restore (the same predicate); **beyond both limits** (review r6, finding 6): `jumpRange` =
  2⁴⁵ m with the marker 2⁴⁶ m away (also beyond §9's 2⁶¹ µm) refused 21, not 13; the route drives are never refused it.
- **Target at the end of time** (r2 finding 7): a ship restored at tick `2⁶⁴ − 2` with a target selected at that tick
  and a positive delay steps one tick without overflow; its delay bit is 0; with a delay of 0 it calibrates on that
  tick. At the resulting tick `u64::MAX`, `uc_schedule` returns `UC_OK` with `next_tick = 0` and `next_deadline_ns = 0`
  (review r11, finding 7), the publication and a checkpoint restore, and the next step is refused by the counter
  exhaustion policy, the session then terminal.
- **Publication** (r2 finding 5; r3 finding 12): `UcQuantum` in every untargeted state (a new ship, Idle, Spooling and
  Spooled without a target, Transit, Cooldown, after ClearTarget) has `flags` bits 0–4 and `calibration_ppm` 0; a
  targeted ship that turns and moves after its stage 3q is checkpointed and restored: restore-equal (§8.2; its
  `UcQuantum` field by field, the restored publication's transient arrays empty). The same comparison at a segment boundary (the last stage-one tick,
  the first cruise tick, the first braking tick: `phase` names the tick just moved), on the arrival tick and on a
  drop-out tick (every leg field 0, `speed_mm_s` 0, the exit velocity in `UcMotion`); `calibration_ppm` at
  the largest `max_ppm` a binary32 requirement can give (review r7, finding 10: no binary32 value converts to exactly
  2⁵⁰ ppm): `maxCalibrationRequirement` = 1,125,899,904 (an f32, `max_ppm` = 1,125,899,904,000,000 ≤ 2⁵⁰), with
  `calibration` = `max_ppm`, end to end through the publication (the `u128` product `10⁶ × calibration` is about
  2⁷⁰); the next binary32, 1,125,900,032 (1,125,900,032,000,000 ppm > 2⁵⁰), is refused at admission.
- **The watermark** (review r3, finding 2; review r4, findings 2–3; review r5, finding 6), as §8.1 splits it:
  **measured in a bound session** (one tick with a full caller queue, registrar transitions for many ships and their
  quantum events; the events counted by source, their total above 128 and within 196,992, the watermark advanced by
  it; `uc_checkpoint` and `uc_restore` there return `UC_UNSUPPORTED`); **round-tripped in an unbound offline
  session** (a tick of more than 128 events checkpointed and restored, restore-equal: the new revision's arrays empty,
  the events compared from the next tick; a step started at exactly `u64::MAX − UC_EVENTS_PER_TICK_MAX` emitting one
  event, its checkpoint and restore, restore-equal, and the following step refused before stage 1 with the state
  unchanged).
- **Restore of spool, calibration, departure and cooldown** (review r4, finding 6; review r5, finding 7): a Spooled ship
  just retargeted with a positive delay, its `calibration` forged to the requirement, is refused; so is calibration in
  Idle, without a target, or above `n × step_max` (§8.2: in Spooling `n` is also bounded by `spool`; the Golem that
  held its target 400 ticks in Idle and spooled one tick, claiming two steps, is refused, one step admitted); a
  Spooling ship with `spool` 0 or above `K`; a Spooled ship at `K < spool_ticks`; **a forged early departure** (the
  route's leg restated with `departure_tick` 390, its index, position and remainder consistent) refused, and the real
  departure at 391 = `k_min` admitted; **the departure from its own geometry** (review r8, finding 1): the Golem with
  the synthetic 1,000 km range and the marker exactly 1,000 km away in a static identity frame (requirement
  `max_ppm`), a Transit leg departing at 391 refused and at 691 = `k_dep` admitted; a leg whose `origin_pos` does not
  carry to `start`, or whose `origin_q` does not carry to the held orientation, or is beyond the process angle (18), or
  whose origin lies inside its body's obstruction sphere (7), refused; a Cooldown at `K < k_min`; and `cooldown_end`
  beyond `K + T_cool`. **Early cooldowns from the drive's own speeds** (review r8, finding 2): the Golem at `K` = 391
  (392 admitted, 391 + 864 refused) and at 392 (`T_cool` admitted, `N_min` = 2); **review r8's slow drive** (`D` =
  2 mm/s, `E` = 0, `A₁ = A₂` = 1 mm/s², 14.4 s: `N_min` = 64) at `k_min + 1` with 7 ticks admitted and 8 and 864
  refused, at `k_min + 2` 7 admitted and **14 refused** (review r9, finding 3), at `k_min + 3` 14 admitted, and `T_cool`
  admitted only from `k_min + 63`; the flat drive (`D = E` = 1 mm/s, `top_E` = 1, `N_min` = 18) with `T_cool` admitted
  at `k_min` (its speed past the ramp's top is `D_v`); **the slow drive with a 3,000 s cooldown** (review r10, finding 2;
  `T_cool` = 180,000): at `k_min + 1`, 1,500 admitted and 1,501 refused (round 9's `v_E(1) + 1` admitted 1,502).
  **What the
  sample decides** (review r6, finding 7): a Spooled ship with the delay elapsed and an available, unobstructed sample
  beyond the warning angle (`sample_cos < c_warning`) and non-zero progress is refused (after re-aligning it could
  Engage without calibrating); an eligible in-band sample with progress above `min(P + step, requirement)`, or below
  `min(step, requirement)`, is refused: on review r7's drive (`rate` 60 per s, `min = max` = 1, `θ_p` = 60°, so
  `c_process` = 500,000, `step` = 500,000 at it, `step_max` = 1,000,000), the first eligible tick with
  `sample_cos = c_process` restores with 500,000 and is refused with 1,000,000, so the ship cannot Engage a tick early
  (review r7, finding 1); **a Cooldown at `K = k_min`** restores with the Golem's legal end 392 and is refused with
  391 + 864 (review r7, finding 8); beside them a stalled sample, an unavailable one and an obstructed one that keep
  their progress restore, restore-equal; and a ship in Transit with a non-zero actuation summary is refused. **What the
  session proves unreachable** (review r9, finding 5): a ship with pilot epoch 0 in any state but the created one
  (targeted, Spooled, Transit) refused; **an otherwise pristine ship with the forged occupied tuple `(holder A,
  epoch 0)` refused** (review r10, finding 1), beside a pilot who departed and then released the seat (a vacant seat,
  a positive epoch), which restores and whose leg continues to arrival; a Cooldown in a bundle whose only destination is
  on its parent's surface refused, and **a Cooldown of the admitted 1 m-range drive in a bundle whose only destination
  is a 24 km station refused** (review r10, finding 4); **a station-to-star leg checkpointed after its first move
  with both epochs at 1 refused**, and with unequal epochs refused, beside the root-to-station leg restored with both
  at 1 (review r10, finding 3). **Malformed historical inputs** (review r9, finding 2): an all-zero and a non-canonical
  `origin_q`, an `origin_pos` and a `start` one s-unit beyond F4's range, `departure_tick` 0 and `K + 1`, and an
  `origin_frame` naming no frame or a ship frame, each refused through `uc_restore` before any carry or matrix is
  formed.
- Cooldown: 864 ticks after arrival and after a refused arrival; the abort scaling at a known speed; `QT_READY` and
  Idle afterwards, every field 0. **The clamp** (review r5, finding 2), on review r5's flat drive (`D = E` = 1 mm/s,
  `A₁ = A₂` = 1 mm/s², `v₀ = 0`, `L` = 3,959,999 s-units, cooldown 3,600 s; `h` = 61, `c` = 3, `N` = 125, `d(63)` =
  60,001): Abort at `index` 63 accepted (`63 < h + c` = 64), `N_eff` = 124, `T_abort` = 216,000 = `T_cool` (216,004
  without the clamp); **at an ordinary `k₀`** the drop-out sets `cooldown_end = k₀ + 123 + 216,000` and **every tick of that
  cooldown restores**, checked linearly (review r8, finding 8: a full suffix replay from each of 216,000 checkpoints in
  both receiving sessions is over 46 billion ticks per target): the uninterrupted timeline runs once; at each cooldown
  tick `K` its checkpoint is restored into both receiving sessions and the **short form** of restore-equal is checked
  (the state at `K` and the next tick `K + 1` against the timeline, §8.2); full suffix replays through `QT_READY` and
  the first Idle tick run only from the cooldown's entry tick, its last tick and the Idle transition (every saved
  counter value is still restored once, and the ready event replayed from three anchors); **at the admission boundary**, `k₀` with
  `k₀ + N − 1 + T_cool = 2⁶⁴ − 1` (admitted), the same Abort gives `cooldown_end = 2⁶⁴ − 2`, representable, which
  checkpoints and restores (without the clamp it would be `2⁶⁴ + 2`). Every Abort index of that leg has
  `k_end + T_abort ≤ k₀ + N − 1 + T_cool` (oracle sweep).

**The route geometry** (finding 1), against a 256-bit rational oracle:
- the radius predicate on its own (review r4, finding 13: Engage may still refuse such a short leg by its minimum
  length, so the predicate is asserted separately from Engage): `(R, 0, 0)` refused and `(R + 1, 0, 0)` admitted on
  an axis; `(R, 1, 0)` for the exact `R² + 1` admitted; a diagonal at the boundary by an exact Pythagorean triple; and
  `r = 1 µm`;
- `A` within `ε_A` of `A*` for: an axis (exact), a diagonal, `r = 1 µm` with `|d|` just above `R`, `|d|` at 2⁷³ (the
  shifted case), and 10,000 random cases; `|A − M|` within `ε_A` of `R`, never assumed `≤ R`; **the attained extremes**
  (review r8, finding 7): `d` with three components `−(2⁶³ − 1)` (σ = 1, each `d′ᵢ = −2⁶²`, the sum exactly 3 · 2¹²⁴),
  and `R` = 3,600 with `d` = (3,600, 1, 0) (`|A − M|² = R² + 1`), both against the oracle, and a `Δ` with the same
  extreme components through `L`'s shift;
- the route length (r2 finding 4): `| |Δ| − L | < 2^τ (1 + √3)` on random routes; review r2's short diagonal
  (`M` = 0, `R` = 3,600, `S` = (1,801, 3,119, 0): `A` = (1,800, 3,118, 0), `L` = 1) refused 13, and a diagonal with
  `L` just above 2²⁰ admitted with `| |Δ| ÷ L − 1 | < 2⁻²⁰`;
- the grid-edge arrival: a planet destination directly below the route frame (a spinning link only) admitted with
  equality in §9's margin, the carried arrival inside the grid on both targets;
- **the static rotated chain** (review r6, finding 4; review r7, finding 3): Astra's construction on its **own
  synthetic world**, not the route fixture (shrinking the route planet's grid would leave its 1,080 km atmosphere and
  its moon outside it, which F5's admission refuses): a star frame, an intermediate static frame with `world.json`'s
  station quaternion, below it a body at (10¹², 0, 0) m with no child body, its grid 1,050,001 m and its `R_out`
  (terrain radius plus atmosphere height) at most 1,050,001 m, a destination with arrival 1,050 km, admitted by the
  margin; **`Content::new` must pass** (F5's body admission, `environment.rs`, included) before the leg is flown: the leg arrives, the runtime check finds the carried position outside the body's
  grid (the PR reports the carried radius; about 1,050,965.6 m by Astra's computation), and the arrival is refused:
  one `QT_DROPPED`, no `QT_ARRIVED`, no epoch change, the ship in `F` at `A`; on the next tick F5 does not move it (no
  body is the child of its frame that contains it);
- **the surface destination** (review r3, finding 10; review r4, finding 1; review r7, finding 4): a ship in the
  planet's frame at (0, 0, 1,050 km), above the fixture's city, with a straight path clear of the obstruction sphere,
  targeting the city (`on_parent_surface` true): refused 11; the same ship, aligned and calibrated toward the
  fixture's moon (a body, `on_parent_surface` false, its marker at its origin, so fixed in the planet's frame), passes
  11 and every check up to 12 and is **refused 12**, because the moon is on −Z and its path crosses the planet's
  1,008.9 km obstruction sphere: the witness that the moon passes surface classification, not an arrival (the moon's
  successful arrival starts on the moon side, below); a schema-2 world refused at session creation.

**The plan and the leg.**
- **An independent oracle** (a separate implementation in the test support, from §6.4's formulas, in `i128` and
  `I256` without sharing code with `quantum.rs`) gives `n₁, n₂, h, c, N, T`, every position `Z(n)`, every displacement
  and the emitted peak for the legs of §6.4 and for random profiles within §9's bounds; the rules match it exactly.
- **Against the client's continuous law** (the binary64 reference of §2.2, all three branches, `D = E` as a
  zero-duration stage two): the duration within [−2, +4] ticks and the peak within `3 a_max` **for the gated domain**
  (§6.4: 3,000 routes from 1 km to 40 Gm, the three route drives, `v₀ ≤ min(E, 300 m/s)`), with the extremes reported;
  outside it reported only, including review r3's moving departure (1.5 m, `v₀ = E`: two ticks at 45 m/s, the peak
  computed from the emitted ticks) and a `D = E` drive.
- **Exactness:** every full leg ends at `A` exactly; every tick satisfies §6.5's invariant (256-bit check); the
  velocity is within one v-unit of each tick's position change.
- **The ramp** (r2 finding 3): for every profile tested, every acceleration is non-negative and the ramp ends at
  exactly `D_v`; review r2's falling profile (`n₂` = 16,639, last acceleration 1,018, not −122) and 2,000 random rising
  and falling profiles; `mul_div` against a big-integer oracle at its extremes (products of 2¹³⁶ and 2¹⁵³, ties).
- **The scaled law** (review r3, finding 4; review r4, finding 4): on every leg tested, interior moves have
  `−1 < e(n) < 1` and the middle move `0 ≤ e(n) < 2`, so `0 ≤ d(n) ≤ W(n)` (the middle `≤ W(n) + 1`); the
  acceleration error lies in `(−2, 2)` between interior moves and in `(−3, 3)` at the middle (the fixture's tick 388:
  +1.934852422; the flat `D = E` = 1 mm/s leg's 56,842 / 56,844 moves); on the fixture the two central moves are equal;
  exact symmetry except the central pair when `N` is even and `L` odd; `κ` and the emitted peak as Appendix B; after a
  cut, the braking moves repeat the ramp's in reverse, jitter included.
- **`a_max`**: defined and used at `h = 1`, mid-ramp, and after the full ramp.
- **Short and long routes**: `h = 1` (a route at most `2 v(1)`), a full ramp with a long cruise (`c` = 2,083), a cruise
  of one tick, `v₀ = E_v` (`n₁ = 0`).
- **Counters and ticks** (finding 2): a drive at `D` = 1 mm/s on routes giving `N = 2³² − 1` (admitted, planned in
  closed form) and `N = 2³²` (refused 13); `k₀` near `u64::MAX` with `k₀ + N − 1 + T_max` at `2⁶⁴ − 1` (admitted)
  and `2⁶⁴` (refused); **the progress product** (review r3, finding 3) at 2¹²⁶ admitted, 2¹²⁶ + 1 refused, and a case
  whose exact product exceeds 2¹²⁸ refused 13 by the checked multiplication, the ship untouched (frame, epochs, pose,
  quantum state). **The longest leg past planning** (review r4, finding 5; review r5, finding 11: stepping each
  midpoint checkpoint to the arrival would take over 2³² host ticks per target): on the `N = 2³² − 1` leg (`D = E` =
  1 mm/s, `A₁ = A₂` = 1 mm/s², `v₀ = 0`, `h` = 61, `c` = 4,294,967,173, `L` = 257,698,034,160,000 s-units, about
  71.6 km; its middle move is `n` = 2³¹), checkpoints are **built from the oracle's state** at a chosen `index` (the
  departure tick at or after `k_min`; restore validates them as any checkpoint) and restored:
  - **a bounded window across the midpoint**: restored at `index` = 2³¹ − 8 and stepped 16 ticks, through the middle
    move and the first ticks where `2 · index` leaves `u32` and `Z` takes its mirrored branch; each tick's position,
    remainder, velocity and `UcQuantum` equal the closed-form oracle's (`Z(n)` from `Wc(n) = P(h) + (n − h) D_v` in
    the cruise), and a checkpoint taken inside the window restores and continues equally;
  - **independently, at `N − 1`**: restored at `index` = 2³² − 2 and stepped once: the actual arrival, at `A`
    exactly, with its crossing, its event and its effects (the event rule above); the restored Transit publication
    at `N − 1` predicts `arrival_tick` = `k₀ + N − 1`, and the arrival publication's header tick is that tick (its
    `UcQuantum.arrival_tick` is 0: the leg has cleared; review r6, finding 9).
  The whole case runs in a few hundred host ticks on each target, so it is a routine cross-target gate.
- **Abort** (finding 3; review r3, finding 1): in the Engage's own batch (`index = 0`: `QT_ABORTED` and `QT_DROPPED`
  in stage 1, settled, the ship at `S`, `T_abort` from `v₀`); at the first ramp tick, mid-ramp, at `h − 1`, in the
  cruise (`i > h`: the braking mirrors the ramp, `N_eff = i + h`); on a leg with `h = 1` whose `N = 2` (an Abort at
  `index = 1` is refused 16: there is no tick on which the drop-out could fall, and the rule of §6.6 never accepts one);
  refused when `index ≥ h + c` (16) and outside Transit (15); **in the second half of a long cruise** (review r4,
  finding 11: the 10 Gm leg at `index` 1,800 and 2,840 accepted, at 2,841 refused 16); the drop-out position equals the oracle's, no epoch
  moves, `QT_DROPPED` once, `T_abort` from `d(i)` (clamped, §5.3). **The Abort's instants, each checkpointed separately** (review r7,
  finding 5: stage 4q makes the first braking move in the **Abort command's own tick**): the publication of the tick
  before the Abort (`index = i`, no cut); the **Abort tick's** publication (`index = cut = i + 1`, flags bit 5, the first
  braking move made, `phase` 4), except when **`N_eff = i + 1`** (review r8, finding 3: at original `index = 1`, and for a cruise
  Abort on a leg with `h = 1`), where that publication already shows Cooldown with the leg cleared (the cut is visible
  only inside the rules call): on §6.4's flat leg (`D = E` = 1 mm/s, `v₀ = E`, `L` = 1,080,002 s-units; `h` = 1,
  `c` = 17, `N` = 19) an Abort at `i` = 3 is legal, `N_eff` = 4, and its tick publishes Cooldown; the tick after; and the last braking
  tick. Each, restored and stepped, is **restore-equal to the uninterrupted run** (positions, recoverable receipts, cooldown and state hashes at the restored tick; events and
  receipts from the next tick) — including the 10 Gm cuts at
  1,800 (`cut` 1,801, `N_eff` 2,558, the drop-out 6,197,289.491 km along) and 2,840 (`cut` 2,841, `N_eff` 3,598, the
  drop-out 9,996,347.060 km along), which round 4's restore refused (review r5, finding 1; Appendix B).
- **A second Abort** (r2 finding 1; review r3, finding 16): in the same batch as a first Abort at `index = 0` (refused
  15, the ship already in Cooldown); in the same batch as a first Abort at `index > 0` (19, also when `N_eff = i + 1`:
  the drop-out waits for stage 6); on the next tick 19 while braking continues (`N_eff > i + 1`) and 15 when the leg
  dropped out in the Abort tick (`N_eff = i + 1`, the flat leg's `i` = 3); in each case `cut`, the effective plan and the
  remaining motion are unchanged. The `index = 0` assertion stays separate (no Transit publication precedes it).
- **The settled tick** (r2 finding 2; r3 finding 6; review r4, finding 10): a ship that applied thrust on the tick
  before (non-zero actuation) Engages and Aborts at `index = 0`: the tick's `UcActuation` has mode SCM and every demanded
  and applied fraction zero, while its pilot, entity and generation are unchanged (the occupied pilot who ordered
  Engage and Abort is still published; review r13, finding 5: the record is not "all zero"), in the run and in a
  restore-equal round trip, and its publication has the ship at `S` with the exit velocity; the counters show no sample, stage 3q, model step, integration, contact or crossing
  for it on that tick; on the next tick it is stepped as an ordinary ship in Cooldown (F5's crossings included); a
  checkpoint taken after the settled tick restores and replays equally.
- **No spatial work, bounded work** (F0's exit; review r3, finding 16). Counters per entity over its whole tick for
  environment samples, gravity walks, link walks (`World::link`), carries, containment tests and stage-6 crossing
  evaluations: a ship in Transit with no order that tick records **zero** in each on every tick before its last (the
  arrival's own carry and grid checks come once, on the last). A second counter set records the step's operations
  (closed-form speeds, 256-bit divisions, progress steps): per tick it stays within a fixed bound **per segment**
  (ramp, cruise, braking), the same bound at 1 km and at 40 Gm, at 1,500 m/s and at `D`, at the first tick and the
  millionth; the segments' bounds may differ from each other. A session with 0 and with 1,000 ships in transit records
  the same totals for every other entity.

**Departure and arrival.** **The next-tick witnesses** (review r8, finding 5): every test below that asserts "F5
changes nothing on `k + 1`" arrives with `v₀ = 0`, latches no demand during the leg and gives the ship an explicit
hold on `k + 1` (a zero demand), and has its endpoint at least 1 km from every boundary F5 tests: inside `G`'s exit band
by 1 km or more, and 1 km or more outside every child body grid of `G` (the station leg's endpoint is 950 km inside the
planet's 2,000 km grid and 1,632.5 km from the moon's centre, 1,332.5 km outside its grid; the moon-side arrival's is
150 km inside the moon's 300 km grid; the at-rest child-grid arrival's about 17 km inside it).
- **Arrival into a spinning body frame:** on the route fixture (`uc-pack/fixtures/route.json`, above: the station's
  destination on the planet's line, Green Glade's arrival 24 km and obstruction 8 km; the planet's arrival 1,050 km and
  obstruction 1,008.9 km). The Golem at the fixture's spawn (station frame (+1,000 m, 0, 0), identity, at rest):
  - departure from the station frame to the star frame, one membership increment, `QT_DEPARTED`;
  - the plan: `n₁ = 1`, `n₂ = 757`, `h = 579`, `c = 0`, `N = 1,158` (Appendix B's oracle values for
    `L = 1,287,993,655 m`);
  - with the remote destination present (its centre beyond §9's 2⁶¹ µm cap, its sphere disjoint from the route's
    bounding box): the same plan, the same arrival tick, the same frame and one `QT_ARRIVED`, as without it (review
    r15, finding 1);
  - arrival at `k₀ + 1,157`: the ship in the planet's frame, its position the analytic arrival point rotated by
    `q(k)` within `ε_A` plus the link bound (F5 §2.4), its velocity the exit velocity rotated without the cross term,
    angular zero; **exactly one** membership increment and **exactly one** `QT_ARRIVED` for the leg, and no
    `QT_DROPPED`;
  - F5's crossings did not run for the ship during the leg (the counters) and, under the hold above, do not move it
    on `k + 1` (it is inside the grid with the clearance above); the planet's gravity applies from the next tick, and a reference-model Golem holds there.
- **Same-frame arrival** (review r3, finding 11): a ship inside the planet's frame, 1,500 km from its centre, on a
  line whose arrival point lies in no child grid, targets the planet: `F = D = G`, the leg arrives in the planet's frame
  at `A` with **zero** epoch increments and exactly one `QT_ARRIVED`; tested separately from the station → planet leg,
  which requires one crossing.
- **Nested bodies** (finding 10; review r4, finding 1; review r7, finding 4): the moon's destination, from inside the
  planet's frame (`F` = the planet; only the moon spins below it, its marker at its origin), **starting on the moon
  side**: the ship at rest at planet-frame (0, 0, −1,600 km), facing +Z (outside the moon's 300 km grid, inside the
  planet's, with no gravity there); `d` = (0, 0, −350 km), `A` = (0, 0, −1,400 km), a path clear of the planet's
  obstruction sphere and outside the moon's 50 km one: one arrival crossing into the moon's frame (the ship's frame is
  the moon's, its position `A` carried within the bound), one membership increment, one `QT_ARRIVED`; at rest
  (`v₀ = 0`, held), F5's rule makes no change on the next tick. Two margin cases, separately
  (review r6, finding 5): the moon destination at equality of the moon's margin (arrival 299,999 m in the 300 km grid)
  arrives inside the moon's grid, its position also inside the planet's with at least `h` to spare (asserted); a
  planet destination at equality of the planet's margin arrives inside the planet's grid.
- **An arrival inside a child grid**, in both forms (review r4, finding 8; review r5, findings 4 and 5), each with a
  path clear of every obstruction sphere and the ship at rest after arrival:
  - **from the star frame** (`F` = the star, `D` = the planet, the arrival point inside the moon's grid): committed
    into the moon's frame (`G` = the moon), one increment of the membership epoch and of the ship frame's epoch, one
    `QT_ARRIVED`;
  - **from inside the planet's frame** (`F = D` = the planet, `G` = the moon): the same, **one** increment of both
    epochs and one `QT_ARRIVED` (round 4's `D = F` branch would have claimed none), beside the same-frame case above
    with zero;
  - in both, the publications as §8.1 states them: the last Transit publication (tick `k − 1`) has `destination` = the
    planet + 1; the arrival publication has the ship in the moon's frame, `UcQuantum.destination` 0 in Cooldown, and
    one `QT_ARRIVED` in the tick's events; at rest and held, F5 changes nothing on the next tick (no membership change before
    F7 takes control).
- **The exit velocity's frame** (review r16, finding 2): a planet destination whose arrival point lies inside a child
  moon's grid, **off the moon's spin axis**, the moon spinning: with `v₀ = 0` the published velocity in `G` (the moon) is
  zero, and its value carried up into `D` (the planet) by F4's link algebra equals the moon's `Ω × r` at `A` plus the
  moon link's own terms, non-zero (asserted against the oracle); with `v₀ > 0` the published velocity in `G` is the exit
  velocity rotated down to `G`.
- **A moving exit** (review r7, finding 2): the planet's destination with its arrival point just inside the moon's
  grid, on the side facing the planet, and `v₀ > 0` so that the exit velocity (toward the planet's centre) has an
  outward component relative to the moon that carries the ship more than `h` beyond the moon's grid in one tick: one
  `QT_ARRIVED` at `k` into the moon's frame (one increment of each epoch), then at `k + 1` an ordinary F5 exit into the
  planet's frame (one membership increment, **no** event), and nothing more; the oracle predicts both positions.
- **Return to the station** (review r8, finding 5): a ship in the star frame targets the station's destination: it
  arrives in the station's frame at the 24 km arrival radius, far outside the station's 500 m grid box, with one
  `QT_ARRIVED` and one increment of each epoch; nothing about the station's grid is asserted (it is not a membership
  rule), and on `k + 1` F5 leaves it in the station's frame (F5 crosses body grids only).
- **Refused arrivals** (finding 7), separately:
  - **permanent:** a ship restored with its membership epoch at `u64::MAX` arrives: `QT_DROPPED`, never `QT_ARRIVED`,
    no epoch change, the ship at `A` in `F`; on every later tick F5's entry is refused, unevented, and the ship stays
    in `F`;
  - **clearable:** a transiting ship carrying a chain at the depth limit: `QT_DROPPED`; when a carried ship leaves by a
    command reframe, F5's entry commits on the next tick (one membership increment, no event).
- **Refusals with geometry:** 7 by a ship calibrated on the planet's obstruction sphere (on it, so calibrating) that
  then moves 1 mm inside before Engage, refused 7, and admitted on the sphere (review r10, sweep: a ship created
  inside the sphere never calibrates, so its Engage gets 3 first); 8 from the hangar
  frame; 9 from a ship frame; 10 at the radius boundary (above); 11 targeting the city (above, and from the star
  frame); 12 with a path grazing the planet's obstruction sphere one µm inside, admitted one µm outside, a start
  inside a sphere skipped by the segment test, and **the endpoint test** (review r8, finding 4): review r8's offset
  marker (a static body, marker +20 km, arrival 100 km, obstruction 90 km, the ship at −85 km in a sibling station
  frame, `A` at −80 km) refused 12 at Engage and on restore, beside the route's station departure (its start inside
  Green Glade's sphere, its endpoint outside every sphere) admitted; **the moving moon** (review r9, finding 6): a
  test-only variant with a moon off the planet's spin axis whose obstruction sphere is clear of `A` at `q(k₀ − 1)`
  and, carried by the spin, covers `A` at the arrival tick: Engage admitted; the leg arrives with one `QT_ARRIVED`
  into the frame that contains `A` (the moon's, `A` inside its grid), at `A` inside the moon's obstruction sphere at
  `q(k)` (asserted), no `QT_DROPPED`; then, while it stays there, the receipts it can actually get (review r10,
  finding 5): an immediate Engage is refused **4** (Cooldown; arrival cleared target and calibration); after the
  cooldown, Spool and Target leave calibration at 0 inside the sphere (published flag bit 4 set, `calibration_ppm` 0),
  and Engage is refused **3**, which precedes 7 in §4.4's order; **refusal 7 itself** is exercised separately by a ship
  calibrated outside a sphere that then moves inside it before Engage (its progress kept, not reset), refused 7; 14 with a departure reframe beyond the
  admitted range; 18 at 6°; 20 (above); 21 (above).
- **Refusal 11's fixed-marker test, on its own** (review r12, finding 5: the Lorville cases stop at the surface flag,
  so they pass with the fixed-marker check deleted): on the moving-moon variant, a ship in the **star frame**, aligned
  and calibrated toward a non-surface moon whose centre moves with its planet's spin, Engages: refused **11** (tagged),
  its state unchanged; paired with the same moon-origin marker targeted from the **planet's frame**, where only the
  moon's own spinning frame lies below `F` and its marker is its origin, which passes 11 and departs.
- **A departure from the registry root** (review r9, finding 1): a ship in frame `0` targeting the route fixture's
  station (its marker fixed from the root: no frame on the path spins): `F` = `origin_frame` = 0, no departure reframe;
  checkpointed after its first move and replayed through its arrival in the station's frame, restore-equal in both
  restore paths (same session and fresh session).
- **Which tick:** the departure reframe reads `q(k₀ − 1)`, the arrival `q(k)`; checkpoints at `k₀ − 1`, `k₀`,
  `k₀ + 1`, at the ramp's end, in the cruise, at the first braking tick, and at the last tick − 1, restored and
  stepped, are restore-equal to the uninterrupted run (§8.2).
- **Swapped ids** give the same outcomes; a passenger carried in a transiting ship stays carried.
- **Seam:** the quantum cases replay under the substitute model with the same leg (transit is model-independent: the
  positions and the arrival are identical under both models, byte for byte, from `k₀` to the arrival).
- **Restore** (finding 9; review r3, finding 7; review r4, finding 7; review r5, findings 1 and 7): §8.2's
  malformed-checkpoint set, including a future cut (`cut = index + 1`), `departure_tick = 0`, a forged early departure,
  and a transit whose plan, pose and remainder all agree but whose path crosses a third destination's obstruction
  sphere (refused by the re-run predicate); and its round trips, the 10 Gm cuts at 1,800 and 2,840 among them.

**ABI.** `UC_QUANTUM` round trip and admission refusals; the v3.3 buffers and publication, mixed coverage
`UC_INVALID`, a v3.2 caller still served (its prefix); the `UcQuantum` fields at each phase and its 104-byte layout
in Rust and C; `UC_EVENTS_PER_TICK_MAX` in the header; the game builds and its corpus run equals `uc-bot`.

**Corpus** (`uc-conformance/src/scripts.rs`; goldens per model; `check_determinism.ps1` equal on both targets; every
case names the route fixture's digest as its `pack`, resolved by `toy::built_in`, and is listed in `NEW_IN_F6`):
- model-independent: `quantum-states` (orders, refusals and their receipts), `quantum-batch` (the batch sequences
  above), `quantum-calibration` (with the zero-delay ship, ordinal 1: a retarget that loses calibration and takes its
  first new step in the same tick), `quantum-leg` (the fixture's route with the Golem's profile: spooled at 318,
  calibrated at 390, departure at 391 = `k_min`, arrival at 1,548; 1,600 ticks, restore inside the ramp),
  `quantum-short`, `quantum-long` (a cruise), `quantum-abort`, `quantum-refusals`, `quantum-dropped`,
  `quantum-same-frame`;
- **only what the bundle's content and millimetre placements can produce** (review r9, finding 7 and sweep). The
  bundle's ships are the Golem (ordinal 0), its zero-delay twin (1) and, for refusal 21 and the finite-range
  departure, a third twin with `jumpRange` = 1,000 km (f32 1,000,000; ordinal 2). Every Golem-profile cruise has
  `h = top ≥ 757`, so:
  - `quantum-abort` covers the `index = 0` Abort, the terminal ramp Abort at `i = 1` (`N_eff` = 2, Cooldown on the
    command tick), mid-ramp and `h − 1` Aborts on the route, and **both late-cruise cuts** (1,800 and 2,840) on the 10 Gm
    leg, placed so that its path clears every sphere: the Golem in the star frame at the planet's `x` + 10,001,050 km on
    +X, facing −X (exact `L` = 10 Gm; the axial station lies on the other side), with restores at each instant;
  - `quantum-long` is that 10 Gm cruise uncut;
  - `quantum-refusals` covers the codes an order on these placements can produce: 1–13 and 15–19 (13 by a millimetre start
    beyond §9's 2⁶¹ µm from the route frame's origin), and 21 with ship 2;
    14 (an exhausted epoch, a range or angular-rate denial) and 20 at the range extremes need forged or extreme states
    and are rules tests (cross-target);
  - `quantum-dropped` covers the drop-outs after cuts and the clearable refused arrival (a carrier chain built by
    Creates at the depth limit); the permanent one needs a forged epoch and is a rules test;
- **the terminal cruise Abort** (`h = 1`, `i = 3`, review r8, finding 3) cannot come from the Golem profile: it is a
  separately named cross-target synthetic test, `quantum_abort_terminal_cruise` (§6.4's flat drive, `D = E` = 1 mm/s,
  `v₀ = E`, `L` = 1,080,002 s-units, `h` = 1, `c` = 17: the Abort at `i` = 3 publishes Cooldown on its own tick, an
  Abort on the next tick gets 15), whose witness line `check_determinism.ps1` compares on both targets;
- every case prints its quantum events (`quantum <case> <tick> <code> <entity>`) and counts, and with each tick's
  ordered events the tick's final state per the rule above (frame, membership, and positions as full signed
  coordinates, `i128(pos_mm) × 3_600_000 + s_um3600`); `quantum-leg` asserts one `QT_ARRIVED`
  and no `QT_DROPPED`, and on its arrival row (row tick 1,548, which the previous row's `arrival_tick` predicted) the
  ship's `frame` is the planet's content frame, its `membership` one above the previous row's, and its **full** exact
  position the oracle's within `ε_A` plus the link bound, each signed coordinate compared as
  `i128(pos_mm) × 3_600_000 + s_um3600` (review r6, finding 9: `s_um3600` alone is the sub-millimetre remainder, and a
  position wrong by whole kilometres has the same one);
  `quantum-same-frame` asserts the planet's frame and an unchanged membership; `quantum-dropped` the route frame, an
  unchanged membership and the drop-out point.

**The real route** (archive, Windows and Linux; `viewer/verification/WP-F6.md`):
- `uc-bot --quantum-route BUNDLE` on the prepared `phase1_route` bundle: creates the Golem 100 m above Green Glade's
  exterior pad, aligned with Hurston, at rest; Spool and Target at tick 1; Engage when the published flags say
  calibrated and aligned; prints each event, the plan, the arrival tick (the arrival publication's header tick, and the last Transit
  publication's predicted `arrival_tick`, which must agree), the arrival position in Hurston's frame (full s-units)
  and the state hash.
- **The bot asserts the crossing, not only the event** (review r5, finding 12), and exits non-zero on any failure. On
  the arrival tick: (i) the ship's frame (`UcEntityView.frame`) is **the bundle's Hurston frame**, the content frame of
  the `StarMapObject.Stanton1` destination resolved from the bundle (no frame number in the bot); (ii) its membership
  epoch (`UcEntityView.membership_epoch`) and its ship frame's epoch (`UcFrame.epoch`) are **each exactly one above
  the previous tick's publication** (the last Transit tick); (iii) its exact position, each signed coordinate formed as
  `i128(pos_mm) × 3_600_000 + s_um3600`, equals an **independent oracle** within `ε_A` plus the link bound (F5 §2.4: about 5 mm at Hurston): the bot's own computation, apart from the rules,
  of `A` from the departure's `S`, Hurston's marker and arrival radius in the star frame, carried into Hurston's frame
  at `q(k)` from the bundle's spin and epoch; (iv) the last Transit publication names Hurston as its `destination`,
  and the arrival tick's events hold one `QT_ARRIVED` and no `QT_DROPPED`. It prints each of these.
- Run by `scripts/check_determinism.ps1 -QuantumRoute <bundle>` (`build_linux.ps1` passes it to the Linux `uc-bot`):
  every line equal on both targets. **F0's exit check: on both Windows and Linux the bot's assertions pass (the ship in
  the bundle's Hurston frame on the arrival tick, both epochs advanced exactly once, its position the oracle's within
  the bound); the arrival tick and the state hash are equal on the two, the arrival tick equal to the oracle's; and
  exactly one `QT_ARRIVED`.**
- Expected (oracle, to be confirmed by the run): Spooled at tick 318, calibrated at tick 390 (90 delay + 300),
  departure at 391 (= `k_min`, §8.2), `N` within one tick of 1,158, cooldown 864 ticks.

**Cost** (§2.4 of the PU design): µs per entity-tick on Windows and Arch, 1,000 ships in transit and 1,000
calibrating, beside F4's and F5's figures, against 3 µs at p99; the Engage pass reported separately (≤ 2¹⁶ steps).

## 13. Register rows (`docs/04-persistent-universe.md` §4)

| Row | Value | Provenance |
|---|---|---|
| 128 m interest cells (re-registered) | the disposition's "quantum progress along the route with explicit arrival crossings" is implemented: a route identity `(destination, F, S, A)`, progress as a per-tick integer along it, one arrival crossing evented once; the 27-cell neighbourhood stays deferred to Phase 3 | **adopt** (WP-F6) |
| Quantum section | kind 6 schema 1: both profiles and every scalar leaf of `SCItemQuantumDriveParams` (Appendix A); F2's units for F2's fields, raw f32 bits for the rest; required of every ship | storage units WP-F2's; layout **Sourced** (`sub_145641070`); the move from kind 3 **Declared** (amends WP-F0, WP-F1) |
| Quantum states and orders | Idle, Spooling, Spooled, Transit, Cooldown; Spool, Unspool, Target, ClearTarget, Engage, Abort under the pilot fence; refusal codes 1–21; generic subject outcomes (`DENIED`/`STALE`, result 0) before any quantum check; every transition's fields (§4.3); at most one cut per leg; the settled incarnation for the rest of its tick (Thrust and Reframe `DENIED`); after cooldown Idle, unspooled, untargeted; the stage-3q sample stored for publication, unavailable when a carry fails | state names **Sourced** (`sub_1455cd770`); our machine **Declared** |
| Refusal receipts | `DENIED` `UC_QUANTUM` on a live ship: `result = (21 << 32) \| code`, code 1–21, self-describing; the checkpoint validator accepts exactly that representation on `DENIED` (on a non-zero lane, generation ≥ 1), besides any valid applied create's id (whatever its value), and does not (cannot) check the command kind | **Declared** (amends WP-F1's receipt contract) |
| Travel law | five segments: `A₁` to `E`, a linear acceleration ramp `A₁ → A₂` to `D`, cruise, the two mirrored; short routes accelerate to half the distance | **Sourced** (`sub_144dd3dd0`, `sub_144dd5950`, `sub_144db5110`, `sub_144db4f80`, `sub_144d8fb80`); the last segment's sign inferred |
| The plan on ticks | §6.4: `n₁`, `n₂`; stage-two speeds rounded cumulatively (non-negative accelerations, exact `D_v`); the law's shortest covering leg (`h`, `c` cruise ticks), scaled by `κ = L ÷ T ≤ 1` with floored cumulative positions mirrored in the second half: never above the law (central tick + 1), symmetric (central pair when `N` even and `L` odd), no plateau step; peak = the largest emitted displacement; `a_max` over `{h − 1, h, h + 1}` in the ramp; `n₁ + n₂ ≤ 2¹⁶`, `N < 2³²`, `k₀ + N − 1 + T_max < 2⁶⁴`; within [−2, +4] ticks and `3 a_max` of the client's law for routes of 1 km to 40 Gm with the three route drives and `v₀ ≤ min(E, 300 m/s)` (reported outside it) | **Declared** (the lattice's form of the sourced law) |
| Route geometry | the radius test exact in s-units; `A` by the shifted construction within 10 s-units; `L` by the shifted root, within `2^τ (1 + √3)` absolutely; routes with `L < 2²⁰` s-units refused, so `L` is within one ppm; progress `pos = S + ⌊Δ travelled ÷ L⌋` with an exact remainder; transit velocity `round(Δ u ÷ L)` | **Declared** |
| Arrival point | on the line from the marker to the ship at the arrival radius; no lateral offset | line **Sourced** (`sub_1455a1b50`); radius field inferred; offset 0 **Declared** (client cvars `v_qdrive.maxArrivalDelta`, `…DistanceForDelta`, random) |
| Route frame and fixed marker | the lowest common ancestor; the marker fixed in it (refusal 11) | **Declared** |
| Start and exit speed | `v₀` the forward speed clamped to `[0, E]`; exit velocity `v₀` along the route, **relative to the final containing frame `G`** (review r16, finding 2); arrival velocity rotated down to `G` without `Ω × r`; angular 0; orientation held | `v₀`'s source **Sourced** (`sub_14562c220`), its reading **Declared**; the rest **Declared** |
| Transit | no environment sample (queries answer the vacuum), gravity, aerodynamics, contact or F5 crossings; no model step; actuation zero | **Declared** |
| Arrival | one frame change from `F` to the destination's frame, continued down into any child body grid of it that contains the arrival point (F5's entry loop at `q(k)`), however many body grids; each body grid on the path checked on the carried position; the final containing frame `G` (`D` or a body below it); success: one `QT_ARRIVED`, with one increment of the membership and ship frame epochs when `G ≠ F` and none when `G = F` (compared with `G`, never `D`; review r5, finding 4); the arrival publication names `G` and no destination (the last Transit publication names it, §8.1); failure (refused reframe, a failed grid check, an exhausted epoch): `QT_DROPPED`, no epoch change, F5's unevented rule afterwards | **Declared** |
| Arrival grid margin | every body ancestor `B` of a destination: `|marker in B| + arrival radius + 1 m ≤ r_B`; the arrival's runtime containment check is authoritative for every chain (a failure is `QT_DROPPED`), the margin a design rule that rules the failure out only for chains of spinning links | **Sourced** design rule (`sub_1455e3c30`) with F5's band **Declared**; the runtime authority **Declared** |
| Spool | `round(60 spoolUpTime)` ticks, linear | field **Sourced**; law **Declared** |
| Calibration | requirement `min + (max − min) clamp(distance ÷ jumpRange)`; progress `cos θ × rate × dt` within the process angle, stall to the warning angle, reset beyond; no latch: Engage checks the current requirement and alignment; power ratio 1; the delay after targeting; not in an obstruction sphere; not in cooldown; admitted `min ≥ 1`, angles `≤ 90°` | law **Sourced** (`sub_14567c030`); `jumpRange` as the range inferred; the Engage recheck, power, delay, cooldown and admission **Declared** |
| Calibration during spooling | progress runs in Spooling and Spooled, as the client's `v_qdrive.calibrate_after_spool` registered value 0 makes it | **Sourced** default (`sub_145643e30`; that the value is the default inferred) |
| Calibration admission and failures | the in-band step at `c_process` must round to at least 1 (a drive that could never calibrate is refused); a failed carry makes the sample unavailable, progress unchanged, Engage refused (20) | **Declared** |
| Range | a marker beyond `jumpRange` is refused (21), where the client jumps partway; exact in s-units: `Σ dᵢ² > ⌊(jumpRange × 3.6 × 10⁹)²⌋` from the f32 bits, unbounded at `2⁸⁷` s-units (review r5, finding 9) | **Declared** divergence (the client's cap, `sub_1455a1b50`) |
| World schema 3 | each destination gains `on_parent_surface` (bool, with its type record's note); a bundle with a world section must carry schema 3 | **Sourced** field; the contract **Declared** (amends WP-F3) |
| Arrival frame below the destination | the arrival continues F5's entry loop below the destination's frame, so it is committed into the deepest body grid that contains the arrival point | **Declared** |
| Counter exhaustion policy | every entry point that would advance a session refuses the call before any mutation if completing it could exhaust the tick, the event watermark, the publication serial (one kept for `uc_stop`) or revision, or a bound registrar's final tick; the session then becomes terminal through F1's existing path, with no further promise | **Declared** (owner-directed, review r14) |
| Restore policy | restore accepts exactly the well-formed states (fields in range, derived values recomputed) that are closed under stepping; it does not prove reachability from creation, and trusts the writing host for history; reachability-style checks are kept only where cheap and closure-preserving, and no new ones are added | **Declared** (owner-directed, review r11) |
| Restore re-runs route refusals | the radius, range, surface and obstruction tests run again on the saved route at `q(departure_tick − 1)`, each by its execution predicate; Engage's pose-dependent steps (7, 8, 9, 18, 20, the departure carry and the requirement `R_dep`) re-run from the stored departure inputs, and the departure no earlier than `k_dep` from `R_dep` (review r8, finding 1); a Cooldown no longer than what can have ended by `K` (`N_min`, the abort indices that can have finished, `N_eff(i) − 1 ≤ K − k_min`, and the `v₀ = E_v` ramp's speeds, `D_v` past its top; review r8, finding 2; review r9, finding 3); stored historical inputs validated before use (`origin_q` canonical, `origin_pos` and `start` in range, `1 ≤ departure_tick ≤ K`, `origin_frame` the root or a content frame); of refusal 14 only the pose-determined parts repeated; the created state while the pilot epoch is 0; Cooldown only with a PR-2-eligible destination (review r9, findings 1, 2, 4, 5); the cut by the Abort's own `cut − 1 < h + c`; the spool by the ticks it takes (`1 ≤ spool < spool_ticks`, `spool ≤ K` in Spooling, `K ≥ spool_ticks` in Spooled); calibration bounded by the ticks after the delay and, while Spooling, inside the spool, and 0 while the delay is pending; this tick's reset, stall or capped step applied to the bound `(n − 1) × step_max` on the progress before it (review r7, finding 1); at `K = k_min`, a Cooldown no longer than `T_abort(E_v)` (review r7, finding 8); `departure_tick ≥ k_min = 1 + max(spool_ticks, delay_ticks + ⌈min_ppm ÷ step_max⌉)` (Golem 391) and `K ≥ k_min` in Cooldown; `cooldown_end − K ≤ T_cool`; the consequences the stored sample decides (zero progress after an eligible warning-angle reset, `min(step, requirement) ≤ calibration ≤ min(P + step, requirement)` after an eligible in-band step); zero actuation in Transit (review r6, finding 7) | **Declared** |
| Surface destinations | a destination whose world-schema-3 `on_parent_surface` is true (the `StarMapObjectType` field) is refused by PR 2 (11) from any route frame; bodies, moons and stations are not; PR 3 lifts it if the owner chooses | `on_parent_surface` **Sourced** (DataCore); the refusal **Declared** |
| Cooldown | `round(60 cooldownTime)` ticks after a leg; after a cut, scaled by `min(u_abort, D_v) ÷ D_v` (the abort tick's speed ÷ drive speed, clamped to 1 before rounding, so never longer than `T_cool`; review r5, finding 2) | **Sourced** (`sub_145651dc0`) |
| Restrictions | within the obstruction sphere about the nearest body ancestor's origin (largest radius among its destinations); `Interior` frames; ship frames; within the arrival radius; fuel, power, towing, interdiction and jump points not modelled | flags **Sourced** (`sub_1455fbf10`, `sub_1455deec0`, `class_148aaf098__vf239`, `__vf240`), the origin **Sourced**; the geometry **Declared** |
| Path obstruction | spheres whose distance to the segment's bounding box exceeds their radius (`Σ gᵢ² > r²`) discarded first, before §9's centre cap (review r15, finding 1; review r17, finding 1); at the departure snapshot `q(k₀ − 1)` only (review r9, finding 6; review r11, finding 6): the segment `[S, A]` against every destination's obstruction sphere (body origin or marker), the segment test skipped for spheres containing `S`, the endpoint `A` tested against every sphere (review r8, finding 4), exact on µm points; not re-tested at arrival | **Declared** (the client raycasts quantum obstacle entities) |
| Abort | accepted while the next tick is a ramp or cruise tick (`index < h + c`) and only once (19); the cut recorded against the original plan; braking mirrors the moves made, up to the ramp (`N_eff = 2i` or `i + h`); the drop-out when `index = N_eff`, at once in stage 1 when the cut leaves no tick (`index = 0`), with a settled incarnation; drop-out in the route frame | **Declared** (the client's emergency state not traced) |
| Admission and engage bounds | §9 | **Declared** |
| Events | `QT_*` codes 64–71, after the tick's command events | **Declared** |
| ABI v3.3, encoding 4, checkpoint v6 | `UC_QUANTUM` 21, `UcQuantum` 104 bytes (every field from stored state; zeros outside Transit), `UC_CAP_QUANTUM`; `UC_EVENTS_PER_TICK_MAX` = 3 × 128 + 3 × 65,536 = 196,992 (registrar transitions included) bounding the event watermark; the host checks the headroom before starting a tick, the validator accepts every completed state (checkpoints exist only for unbound offline sessions); the ship row's quantum state (56 + 324 bytes, the leg carrying its departure inputs); `RULES_VERSION` 4 | **Declared** |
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
| Tick-lattice plan | 6.4 | routes of 1 km to 40 Gm, the three route drives, `v₀ ≤ min(E, 300 m/s)` | duration within [−2, +4] ticks, peak within `3 a_max` of the client's (measured [−1.00, +3.14] and 1.82); outside that domain reported, not gated (a leg of a few ticks is the lattice's) | the client-law comparison |
| The scaled law | 6.4 | always; short routes most | the whole profile lowered by `κ` (0.998 on the route, 0.871 at 30 km, as low as 0.17 at 1 km): never faster than the law, no plateau step, symmetric but for one v-unit; a move's error within (−1, 1) (the middle move [0, 2)), an acceleration's within (−2, 2) (at the middle (−3, 3)), so flat stretches and the braking after a cut jitter by up to a couple of v-units; the duration up to about three ticks above the client's continuous law | plan, scaled-law and client-law tests |
| Shifted radius construction | 6.1 | always | `A` within 10 s-units (2.8 nm) of the exact radial point | the geometry oracle |
| Transit velocity `round(Δ u ÷ L)` | 6.5 | always | the published velocity differs from the tick's position change by at most one v-unit per axis | exactness tests |
| Shortest route `L ≥ 2²⁰` s-units | 6.1 | a jump to a point closer than 291 µm beyond the arrival radius | refused (13); the ship flies it | short-diagonal test |
| Calibration rate admission | 9 | a drive whose in-band step rounds to 0 (a record rate below about 0.00003 per s for the Golem's angle) | refused at session creation instead of never calibrating | rate edge tests |
| Failed carries during calibration | 5.2 | a targeted ship at the admitted range's extremes (carried far out) | no progress and no reset that tick; Engage refused (20); publication bit 6 | failed-carry test |
| Range refused, not capped | 6.1 | a finite-range drive whose target lies beyond its range | the client jumps partway; F6 refuses (21), exactly at the range in s-units, so every leg ends at its destination | range tests, the boundary ±1 s-unit |
| Restore's earliest departure `k_min` | 8.2 | a checkpoint whose leg departed before spool and calibration could finish | refused; the route departs at exactly `k_min` (391) | forged early departure |
| No stored arrival destination | 8.1 | a reader of the arrival publication alone | it sees the frame and the event but no destination; the last Transit publication names it (F7 adds a field if it needs one) | child-grid publication test |
| Surface destinations refused in PR 2 | 3.1, 6.1 | a destination whose map type is on its parent's surface (Lorville) | refused (11) until PR 3, whatever the path; a moon is a body destination and is accepted | surface-destination and moon tests |
| Calibration during spooling | 5.2 | always (the client's default) | the Golem departs at 391, not 619 | `quantum-leg` |
| Settled incarnation | 6.6 | an `index = 0` Abort followed by commands in the same batch | Thrust and Reframe `DENIED` for that incarnation; a re-created incarnation is stepped normally | batch tests |
| Event watermark bound | 8.1 | a very long session at the maximum event rate | the host declines (before any mutation) a call whose ticks could carry the watermark past `u64::MAX`, at 196,992 a tick, and the session becomes terminal (§8.1's exhaustion policy) (about 9.4 × 10¹³ ticks at the maximum rate); every completed state restores | watermark tests |
| Moves' error bounds | 6.4 | always | interior moves within (−1, 1) of `κ W`, the middle move [0, 2); accelerations within (−2, 2), (−3, 3) at the middle; braking after a cut carries the ramp's jitter | scaled-law tests |
| Arrival into a child grid | 7.2 | an arrival point inside a child body's grid of the destination's frame | the ship arrives in that child frame (one crossing, one event, one increment of each epoch even when the route frame is the destination's); the arrival publication carries no destination, the last Transit publication names the parent (§8.1) | child-grid tests, both forms |
| Abort cutoff at the start of braking | 6.6 | an Abort in the second half of a long cruise | accepted (round 3 refused it at the temporal midpoint) | cruise abort test |
| Cumulative stage-two rounding | 6.4 | always | each acceleration within one v-unit of the exact mean over its tick; never negative, the end exact | ramp tests |
| Stored stage-3q sample | 4.1, 5.2 | a ship moved or turned after its stage 3q | the publication shows the sample, not the end-of-tick pose; restore reproduces it | publication tests |
| Lateral arrival offset 0 | 6.1 | several ships to one destination | they arrive on one line; the client spreads them | — |
| Route frame, fixed marker | 6.1 | a destination below a spinning link from the route frame | refused (11) until PR 3 | refusal 11 |
| Obstruction spheres for the client's obstacle raycast; µm predicate | 6.2 | obstacles not in the world section; a start inside a sphere; a path within 2 µm of a sphere | a path the client would refuse may pass, or the reverse; a start inside a sphere is never refused by the segment test, but the endpoint never lies inside a sphere **at the departure snapshot** `q(k₀ − 1)`; a sphere that moves during the leg can cover it at arrival (review r9, finding 6), and a ship left inside a sphere gets 4 in its cooldown and 3 after it (it cannot calibrate there) until it leaves (review r10, finding 5); boundary within 2 µm decided on the rounded points | refusal 12 cases |
| Obstruction centre at a body's origin, largest radius | 4.4, 6.2 | a body with several destination records, or a marker off its origin | the most restrictive radius applies; a marker off the origin does not move the sphere | admission of two destinations |
| `v₀`'s reading and clamp | 6.3 | a ship departing backwards or faster than `E` | it departs from rest, or at `E` | `v₀` cases |
| No rotation in transit, no auto-alignment | 7.1 | the client aligns the ship before departure | the ship keeps the attitude Engage accepted (within the process angle) | — |
| Exit velocity without `Ω × r` | 7.2 | arrival into a spinning frame | the ship arrives at `v₀` relative to the frame it is committed into (`G`), not to the destination's frame when they differ; the inertial carry would add 739 m/s at Hurston's arrival radius | arrival test |
| One crossing for nested grids | 7.2 | a destination below several body frames | one membership increment and event, not one per level | nested-body test |
| Arrival membership at `q(k)` only | 7.2 | an endpoint just inside a child grid with an outward component of exit velocity | one `QT_ARRIVED` at `k`, then an ordinary, unevented F5 crossing at `k + 1` | moving-exit test |
| Obstruction tested at departure only | 6.2 | a sphere that moves in the route frame during the leg (a moon off its planet's spin axis) | the leg may arrive inside that sphere (one `QT_ARRIVED`, into the frame containing `A`); while it stays, Engage is refused 4 in its cooldown and 3 after it (no calibration inside an obstruction sphere); refusal 7 needs a ship calibrated outside that then enters | moving-moon test; refusal 7 test |
| The grid margin is not a guarantee | 7.2, 9 | a destination below a static rotated link at a large offset whose arrival carries outside its body's grid despite the margin | the arrival is refused (`QT_DROPPED`) by the runtime check, never committed outside the grid | static-rotated-link drop-out |
| Refused arrival → drop-out | 7.2 | a depth limit, an exhausted epoch, a failed grid check | the ship stays in the route frame at `A`; F5's unevented rule takes over (forever refused for an exhausted epoch) | the two refused-arrival tests |
| No environment in transit | 7.3 | a caller asking for a transiting ship's sample | the vacuum is returned | query test |
| Transit ignores gravity, air and contact | 7.3 | always | as the client's kinematic envelope | counters |
| Abort by mirrored braking, once; immediate drop-out and a settled tick at index 0 | 6.6 | an abort in transit | the drop-out point is the mirror's; the client's emergency motion may stop elsewhere; a pilot cannot shorten an abort further; an Abort in the Engage's own tick leaves the ship unmoved for that tick | abort, second-abort and settled-tick cases |
| Restriction geometry (codes 7–9) | 4.4 | a ship near a body, in a hangar, carried | refused as the client's flags say, by our frame tests | refusal cases |
| Arrival radius as the arrival distance | 2.3 | the client reads another field | arrival points move by the difference | — |
| `jumpRange` as the calibration range | 2.4 | the client reads another field | the requirement may differ for drives with a finite range (none on the route) | requirement cases |
| Counter exhaustion ends the session | 8.1 | a checkpoint written near a 64-bit counter's end, or a session run for ~10⁹ years | the next call that could exhaust a counter is refused unchanged and the session is terminal: no receipt recovery, cancellation publication or read beyond the existing terminal path | one test per counter, `uc_run_corpus` and the live worker included |
| Restore accepts well-formed, step-closed states and trusts the writer for history | 8.2 | a forged but well-formed checkpoint | it restores and runs: it may publish a Cooldown no leg produced and its `QT_READY`, a stored sample unlike the drive's own, a vacant epoch-1 pilot's leg; nothing it does afterwards breaks an invariant, overflows or is refused on its next checkpoint | closure tests (every accepted state stepped and restored again) and the refusal tests for ill-formed and derived fields |
| Tagged refusal receipts, validated by representation | 8.1 | a caller reading `result`; a forged checkpoint | a `DENIED` quantum receipt's result is non-zero; a checkpoint could carry a tagged result on another lane's receipt and restore would accept it (the executor never writes one) | receipt and checkpoint tests |
| Bounds and rounding | 9, 10 | content or routes beyond them | refused at creation or at Engage | edge tests |

## 15. Contracts this package amends, per PR

| PR | Document | Change |
|---|---|---|
| 1 | `WP-F0-phase1-plan.md` "Flight-model seam" → "Pack data" | the quantum drive moves to kind 6 now; kind 3's `quantum` stays carried and unread; the ship requirement `(quantum, 1)` is the ruleset's, not the model's |
| 1 | `WP-F1-entity-registry.md` §"Content" | F6 adds the pair `(quantum, 1)` (was "F6 therefore adds no pair") |
| 1 | `WP-F2-flight-data.md` §2 "Quantum" | the rules read kind 6; F2's fields are mirrored there and checked equal |
| 1 | `docs/pu/simulation-pack.md` | kind 6, schema 1, its fields and writer; world schema 3 (`on_parent_surface`) |
| 1 | `WP-F3-world-pack.md` §2 (destinations) and the extractor | world schema 3: each destination stores its type record's `onParentSurface`, which the extractor already reads for the marker's provenance; schemas 1 and 2 keep their destination layout (review r10, finding 6) |
| 2 | `WP-F4-flight-rules.md` (restore validation) and `uc-rules` `world.rs` | a ship's pilot holder is 0 while its epoch is 0 (review r10, finding 1); **every live ship's** membership and own-frame epochs are equal, and a transiting ship's are at least 2 after a departure crossing (review r10, finding 3; review r11, finding 1); a latched demand's remaining hold `expires.saturating_sub(K) ≤ HOLD_MAX` (review r12, finding 2); a present latch's pilot non-zero and `1 ≤ latch.epoch ≤ ship.pilot.epoch` (review r13, finding 2) |
| 1 | `WP-F10-scenario.md` §4 ("each input's exact contents") and `scviewer-core/src/scenario_verify.rs` | a vehicle pack holds exactly the `vehicle`, `flight` and `quantum` sections under its resolved record name (§3.2; review r5, finding 3) |
| 1 | `docs/04-persistent-universe.md` §4 | the quantum-section row |
| 2 | `WP-F0-phase1-plan.md` row F6 | the exit check names the route bundle's witness (`uc-bot --quantum-route` on both targets), the oracle's arrival tick and the single `QT_ARRIVED`. This text does not depend on owner question 1; its answer amends F0's trip (PR 3 or F7) separately |
| 2 | `WP-F1-entity-registry.md` (`uc_schedule` at the last tick: `next_tick = 0`, checked addition; review r11, finding 7) and `ucsim/src/lib.rs` | the query's result when no next tick exists; **the counter exhaustion policy** (review r14): every entry point that advances a session (`uc_step(n)`, the live worker, `uc_run_corpus`) checks the tick, the watermark, the serial (one in reserve for `uc_stop`) and a bound registrar's final tick for the whole call before any mutation, and a refusal makes the session terminal through the existing path; checked `tick + 1` in the debt reset and the registrar's pilot transitions |
| 2 | `WP-F1-entity-registry.md` (receipts, the event watermark) and `ucsim::{checkpoint, host}` | a `DENIED` `UC_QUANTUM` receipt's tagged `result` and its checkpoint validation (a non-zero lane, generation ≥ 1); `UC_QUANTUM`'s header `frame` and `frame_epoch` zero at admission, as `UC_PILOT` and `UC_DEMAND` (review r7, finding 9); restore-equal with the receiver's cursor; `UC_EVENTS_PER_TICK_MAX` replacing `UC_QUEUE_CAPACITY` in the watermark bound, and the host's pre-tick exhaustion check (§8.1) |
| 2 | `WP-F5-gravity-atmosphere.md` §2.5, §3.1 | stage 2 and stage 6 skip ships in Transit; the arrival or drop-out replaces F5's step on the leg's last tick; `World::environment` answers the vacuum for them |
| 2 | `WP-F3-world-pack.md` §5.4 | the arrival geometry, declared by F6 (§6.1, §7.2) |
| 2 | `WP-F5-gravity-atmosphere.md` §5.2 (the re-baseline) and `uc-conformance/src/rebaseline.rs` | the frozen comparison goes through the test-only encoding-3 projection (quantum state asserted created, then dropped); F6's cases are classified (`NEW_IN_F6`); PR 1's run is frozen as `f6-pr1-*.json` and every other case equals it (§12 PR 2; review r5, finding 10) |
| 2 | `ucsim::toy` and the corpus | the route fixture `uc-pack/fixtures/route.json` as a third built-in content, selected by its digest (§12 PR 2) |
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
- A stored "arrived at" destination in the arrival publication (§8.1): F7's to add, with its restore check, if it
  needs the destination from that snapshot alone.

## 18. PR 3 — the surface leg (scope fixed now, design reviewed before it starts)

Only if the owner chooses (a). In scope:
- **eligibility by the authored flag** (review r5, finding 8): a destination whose world-schema-3 `on_parent_surface`
  is true (Lorville), as refusal 11 classifies it (§3.1, §6.1), never by frame ancestry (a moon is below a body frame
  and is not a surface destination; it keeps PR 2's normal leg under either owner answer);
- **then, separately, the zone check** for a destination already classified as surface: the ship must lie within the
  grid of that destination's nearest body ancestor `B` (the client's zone rule, `sub_1455e3c30`), else a refusal of
  its own; the route frame is `B`, where the marker is fixed (refusal 11 no longer applies to it);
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
| `heatParams.{preRampUp, rampUp, inFlight, rampDown, postRampDown}ThermalEnergyDraw` | Carried | `heat` (bits, indices 0–4 in this order, §3) |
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

Computed for revision r4 by a fourth independent exact (BigInt) implementation of §6.4 as revised (cumulative
stage-two speeds; the law's shortest covering leg scaled by `κ = L ÷ T`, floored cumulative positions mirrored in the
second half): it emits every position and checks `Z(N) = L`, the non-negative displacements, `d(n) ≤ W(n)` (the
central tick `+ 1`), the symmetry with its one allowed exception and the abort mirror, and takes the peak over every
emitted displacement; a binary64 integration of §2.2's three branches (`D = E` as a zero-duration stage two) gives
the client's figures. The PR's oracle recomputes them again. `L` from Green Glade's pivot to Hurston's arrival point is
1,289,044.655 − 1,050 = 1,287,994.655 km; the fixture's leg (`route.json`'s axial station, §12: the spawn 1 km out on the
planet's axis, so `A` and `L` are exact; review r6, finding 3) is 1,287,993.655 km. Speeds in v-units (1/60 µm/s).

| Leg | `n₁` | `n₂` | `h` | `c` | `N` | `T` | `κ` | Peak (emitted) |
|---|---|---|---|---|---|---|---|---|
| Golem, pivot | 1 | 757 | 579 | 0 | 1,158 | 4,644,740,959,273,069,142 | 0.998286 | 9,052,736,931,433,509 (150,878,949 m/s) |
| Golem, fixture | 1 | 757 | 579 | 0 | 1,158 | 4,644,740,959,273,069,142 | 0.998285 | 9,052,729,902,881,880 (150,878,832 m/s) |
| Gladius, pivot | 1 | 616 | 589 | 0 | 1,178 | 4,649,372,754,049,856,864 | 0.997292 | 9,050,757,685,030,497 (150,845,961 m/s) |
| C2, pivot | 2,677 | 4,243 | 1,043 | 0 | 2,086 | 4,637,863,251,000,000,000 | 0.999767 | 4,441,360,879,310,345 (74,022,681 m/s) |
| Golem, 10 Gm | 1 | 757 | 758 | 2,083 | 3,599 | 36,003,876,625,797,420,954 | 0.999892 | 13,150,583,891,867,602 (219,176,398 m/s) |
| Golem, 30 km | 1 | 757 | 4 | 0 | 8 | 123,966,076,487,810 | 0.871206 | 26,937,991,719,652 (448,967 m/s) |
| Review r2's falling profile (`D` 83,334, `E` 0, `A₁` 600, `A₂` 1), 500 km | 0 | 16,639 | 16,639 | 337,830 | 371,108 | 1,800,003,781,401,496 | 0.999998 | 5,000,029,497 (83.334 m/s) |
| Review r3's moving departure (`E` 60,000, `D` 60,001, `A₁ = A₂` 1,000, `v₀ = E`), 1.5 m | 0 | 1 | 1 | 0 | 2 | 7,200,120,000 | 0.749988 | 2,700,000,000 (45.0 m/s) |

On the fixture the two central ticks are equal (9,052,729,902,881,880 each) where round 2's plateau stepped down to
0.561 of the ramp's end speed. The Golem's ramp accelerations (v-units per tick): `a(1)` = 90,000,000,000 (stage one's
single tick, 0 → 1,500 m/s); the first stage-two acceleration 10,257,956,517,346; the last 24,489,493,945,005. The
falling profile's first is 599,984 and its last 1,018 (round 1's per-tick rounding gave −122).

**Aborts on the fixture** (`N` = 1,158, `h` = 579, `c` = 0; accepted while `index < h + c`): at `index` 1, `N_eff` 2, `u_abort` =
89,845,687,386 (1,497.4 m/s); at 2, `N_eff` 4, `u_abort` 10,330,214,070,564; at 300, `N_eff` 600, `u_abort`
3,899,185,028,239,739 (64,986 km/s), the drop-out 301,683 km along the route; at 578, `N_eff` 1,156, the drop-out
1,282,964 km along; at 579 refused (16).

**Revision r6 and r7 values** (reviews r5 and r6; a sixth independent exact implementation, written for revision r6
and extended for r7, recomputed the 10 Gm plan, the route fixture's geometry from its transforms and the values below):
- **10 Gm aborts in the cruise** (`h` = 758, `c` = 2,083, `N` = 3,599, accepted while `index < 2,841`): at 1,800,
  `cut` 1,801, `N_eff` 2,558, `u_abort` 13,150,583,891,867,602 (219,176,398 m/s), the drop-out 6,197,289.491 km along;
  at 2,840, `cut` 2,841, `N_eff` 3,598, the drop-out 9,996,347.060 km along; at 2,841 refused (16). Both cuts fail
  round 4's restore test `2 (cut − 1) < N` (3,600 and 5,680 against 3,599) and pass the Abort's own `cut − 1 < h + c`.
  The first braking move after either is `d(h)` = 13,150,583,891,867,601.
- **Review r5's flat drive** (`D = E` = 1 mm/s, `A₁ = A₂` = 1 mm/s², `v₀ = 0`, `L` = 3,959,999 s-units): `n₁` = 60,
  `n₂` = 1, `h` = 61, `c` = 3, `N` = 125, `T` = 3,960,000; the only move above `D_v` = 60,000 is the middle move
  `d(63)` = 60,001; with a 3,600 s cooldown (`T_cool` = 216,000) the Abort at 63 (`N_eff` 124) gives `T_abort` = 216,000
  clamped, 216,004 unclamped, which would end 3 ticks past `k₀ + N − 1 + T_cool`; clamped, no Abort index of the leg
  ends past it.
- **The route fixture's geometry** (review r6, finding 3), from `route.json`'s transforms: the axial station's pivot
  is 1,289,044,655 m from the planet (`world.json`'s sourced placement gives 1,289,044,655.155 m, off-axis); the spawn
  1 km toward the planet gives `σ` = 1 and `A` = the planet's centre − 1,050 km on X exactly, `τ` = 1 and `L` =
  4,636,777,158,000,000,000 s-units = 1,287,993,655 m exactly; the plan is the fixture row above (`N` = 1,158, `T` =
  4,644,740,959,273,069,142, `Z(N) = L`, peak 9,052,729,902,881,880); the departure tick's first move `d(1)` =
  89,845,687,386 s-units (24.957 m); with Spool and Target at tick 1, departure at 391 and arrival at 1,548.
- **Earliest departure** for the Golem: `step_max` 16,666,667, `n_cal` 300, `spool_ticks` 318, `delay_ticks` 90,
  `k_min` = 391.
- **The 1,000 km range**: the f32 1,000,000 is `16,000,000 · 2⁻⁴`, so `range2_s` = (3.6 × 10¹⁵)² exactly; `|d|` =
  3.6 × 10¹⁵ + 1 s-units is refused, where round 4's micrometre rounding admitted it. `0x7f7ffffd` is unbounded
  (`≥ 2⁸⁷` s-units; about 2¹⁶⁰); the smallest subnormal gives `range2_s` = 0. Under round 6's sentinel (2⁸⁷, review
  r6, finding 6) `jumpRange` = 2⁴⁵ m (2⁷⁶·⁷ s-units) is bounded, and a marker 2⁴⁶ m away (beyond §9's 2⁶¹ µm too) is
  refused 21. F4's span per axis is `MAX − MIN` = 66,408,278,665,354,385,817,599,999 s-units (86 bits).
- **The longest leg** (`D = E` = 1 mm/s, `A₁ = A₂` = 1 mm/s², `v₀ = 0`): `L` = 257,698,034,160,000 s-units
  (71.583 km) gives `c` = 4,294,967,173 and `N` = 2³² − 1; its middle move is `n` = 2³¹.

**Revision r9 values** (review r8; the same script, extended, and corrected: its earlier versions summed `v(0)` into
`P`, which changed nothing for the `v₀ = 0` rows above and gave a wrong `c` for `v₀ = E` until fixed):
- **The finite-range departure**: the Golem with a 1,000 km range and the marker exactly 1,000 km away needs
  `R_dep` = 10,000,000,000 ppm; by tick 390 it could have 300 steps, 5,000,000,100; `⌈R_dep ÷ 16,666,667⌉` = 600, so
  `k_dep` = 1 + max(318, 90 + 600) = 691.
- **Early cooldowns**: the Golem's `N_min` = 2 (`h` = 1 at `L = 2²⁰` from `v₀ = E_v`), so its bound is 1 tick at
  `k_min` and `T_cool` (864) from `k_min + 1`. Review r8's slow drive (`D` = 2, `E` = 0, `A₁ = A₂` = 1, 14.4 s):
  `n₁` = 0, `n₂` = 120, `v(i)` = 1,000 `i`, `h` = 32, `N_min` = 64; the bound is 1 at `k_min`, `T_abort(1,000)` = 7 at
  `k_min + 1`; **revision r10** (review r9, finding 3): with the finish condition, `i_max` = 0, 1, 1, 2, 2 at
  `e` = 0 … 4 (`top_E` = 120), so the bound is 1, 7, 7, 14, 14: 14 first at `k_min + 3`. The flat drive (`D = E` = 1,
  `A₁ = A₂` = 1): `top_E` = 1, `N_min` = 18 (`c` = 16 at `L = 2²⁰` from `v₀ = E_v`), the bound 864 from `e` = 0.
- **The flat leg from `v₀ = E`** (`D = E` = 1 mm/s, `L` = 1,080,002 s-units): `h` = 1, `c` = 17, `N` = 19; an Abort at
  `i` = 3 is legal and has `N_eff` = 4 = `i + 1`.
- **The offset marker**: marker +20 km, arrival 100 km, start −85 km: `A` = −80 km, inside the 90 km sphere about the
  origin, which also contains `S`.
- **The attained extremes**: `−(2⁶³ − 1) >> 1 = −2⁶²`, three such components square-sum to exactly 3 · 2¹²⁴; `R` =
  3,600 with `d` = (3,600, 1, 0) gives `ρ` = 3,600, `A − M` = (3,600, 1, 0), `|A − M|²` = 12,960,001 > `R²`.

Against the client's law (§6.4): over 3,000 routes from 1 km to 40 Gm with the three drives, duration − client
∈ [−1.00, +3.14] ticks, |peak − client peak| ≤ 1.82 `a_max`, `κ` ≥ 0.17 (the shortest routes); 1,500 random admitted
profiles, rising and falling, satisfy every invariant.

## Changes made in implementation (PR 2)

- **Three divisions a transit tick, not two** (§11). The state keeps `w = Wc(index)` only, so a tick forms both `Z(n)`
  and `Z(n − 1)` (two 256-bit `mul_div`s) besides the stage-two speed: at most three, a constant per segment (measured
  2.76 on average over the 10 Gm fleet). Storing `Z(index)` would add a derived field to the leg.
- **A centre the positions-only walk cannot carry into `F`** (§6.2, §9) lies beyond F4's admitted range of `F`'s
  origin, so it can touch no admitted route: it is treated as discarded, exactly as the relevance filter would, at Engage
  and on restore. The brief does not name this case.
- **The calibration step is applied literally**, `min(calibration + step, requirement)`: when the requirement falls (a
  finite-range drive moving closer) the stored progress is capped down to it.
- **The real-route witness reads the scenario record** (`uc-bot --quantum-route RECORD [BUNDLE [PLACEMENT]]`): the
  ship and its pad come from the record's placement (`phase1_route`'s last: the Golem on Green Glade's pad), so the bot
  names no vehicle; Hurston's destination is resolved by its record `StarMapObject.Stanton1`, as §12 says; the bundle
  path is given explicitly on Linux (a copy). `check_determinism.ps1 -QuantumRoute RECORD` runs it on both targets.
- **The corpus's restore sweep**: the existing full-suffix replay from every boundary is quadratic in a case's length;
  WP-F6's cases (up to 3,930 ticks) take §8.2's short form at every boundary instead, through the C ABI
  (`quantum_cases_restore_at_every_boundary_in_the_short_form`). `quantum-abort` carries one restore boundary (the
  1,800 cut's own tick); the other instants are restored by the rules tests and the sweep.
- **F5's exhausted-epoch tests** forged a ship with unequal epochs, which §15's equal-epoch amendment now refuses; they
  exhaust both epochs instead (the same refusals).
- **Refusal 18 in the corpus** turns the ship by a full yaw demand held 9 ticks (about 6.4° under the reference model);
  under the substitute model the turn differs, and its witness records what that model produces.
- **§12's remaining PR 2 tests, where they live and how they are built** (added before code review; no rule changed, no
  code bug found):
  - *Refusal receipts across a checkpoint, per code.* `uc-conformance` `quantum_refusal_receipts_recover_through_a_checkpoint`
    runs every WP-F6 corpus case through the C ABI; after each tick holding a `DENIED` or `STALE` receipt it restores
    that tick's checkpoint into a fresh session, where a reader holding the writer's cursor gets `UC_RESYNC` and
    `uc_lane_receipt` returns the published words: codes 1, 3–13, 15–19 and 21, the generic `DENIED` and `STALE` (result
    0), and every tagged receipt answers a `UC_QUANTUM`. The corpus's code 2 is always followed in its tick by its
    lane's Target and Engage (3), so it is never the lane's latest receipt there; it is recovered, with 14 (both epochs
    exhausted, a restored state) and 20 (a passenger out of range at its carrier's link), by `ucsim`
    `refusals_two_fourteen_and_twenty_recover_through_a_checkpoint`.
  - *The bound session.* The handoff runs through the C ABI on a registrar (claim, Engage, release and reclaim during
    the leg: pilot (0, 2) then (1, 3); the Abort at epoch 1 `STALE`, at epoch 3 `APPLIED`; an order naming actor 2
    `UC_BAD_COMMAND`). The watermark is measured on one tick holding 128 caller orders, 64 registrar transitions (64
    other actors' seat claims) and 32 ships' `QT_SPOOLED` and `QT_CALIBRATED`: 128 + 64 + 160 = 352 events, the
    watermark +352. One actor holds one seat, so the 64 ships the session's own actor orders get that actor as pilot by
    the host's own trusted path (`Host::submit_pilot`), which the test states.
  - *The live worker* is tested per counter (the tick, the watermark, the serial and a bound live session's registrar
    final tick at a positive origin), injected under the host lock with a command pending and a seeded lateness.
    Review r13's "the last publication readable" is checked in process (the host's latest publication and its checkpoint
    encoding unchanged); through the ABI the session is terminal, so `uc_read` reports `UC_POISONED`, as §8.1's policy
    (review r14) says no further read is promised.
  - *Engage-level geometry* (`uc-rules` `tests/quantum_states.rs`, `tests/quantum_bounds.rs`): the in-range ship F4's
    motion carry refuses uses the station's marker (walked up to the star frame, the planet's parent); the intermediate
    range is two carriers with opposing translations, the passenger one s-unit beyond `MAX` at the first ancestor; the
    range boundary moves a calibrated ship by ±1 s-unit through a restore, and its restore case restates the departed
    −1 leg two s-units out (origin, start and ship together), refused by the range predicate's own message.
  - *The progress product.* Exactly 2¹²⁶ at Engage: a stage-one-only drive whose ramp peaks at `W_max = 2⁵⁸ − 1` (`D = E`
    = 4,803,839,602,529 mm/s, `A₁ = A₂` = 281,474,976,710 mm/s², `v₀` = 671,743 v-units, `h` 1,024) on `L = 2⁶⁸`. Exactly
    2¹²⁶ + 1 is reachable too, since 2¹²⁶ + 1 = 5 · 13 · 29 · 37 · 109 · 113 · 1,429 · 14,449 · 40,388,473,189 ·
    118,750,098,349: `W_max + 1` = 37,932,248,192,010,965 (`h` 59,124) on its cofactor, refused 13; so is the first drive
    one s-unit further (2¹²⁶ + 2⁵⁸), and `D = E` = 2⁴⁶ mm/s from rest on `L = 2⁷⁰` overflows the checked `u128` product.
  - *The longest leg's checkpoints* are built from the oracle's closed form (`Wc(n) = P(h) + (n − h) D_v`, `T − P(N − n)`
    when braking) on the real departure, toward the station from −X; the midpoint window and `N − 1` restore and step
    as §12 says.
  - *Arrivals* (`tests/quantum_arrival.rs`): the moving moon's planet-frame translation is solved from the fixture's own
    spin so that its centre is 49.9 km from `A` across the route at `q(k)` (50.47 km clear of the route at `q(k₀ − 1)`);
    the moving exit puts `A` 0.5 m inside the moon's grid with `v₀` = 300 m/s, and its `k + 1` position is checked
    against the one-tick drift carried up within 100 mm (measured 4.7 mm: that tick integrates the flight model, braking
    in the planet's atmosphere); the margin arrivals are also cross-target witness lines (`quantum margin planet|moon`).
  - *Counters and ticks* (`ucsim` `quantum_tests.rs`): the Target at `2⁶⁴ − 2` and the clamped cooldown's admission
    boundary move a checkpoint's tick field; the 216,000-tick cooldown sweep restores every tick into both receiving
    hosts (the same and a fresh one) in §8.2's short form, with full replays from three anchors (about 19 s); its
    oracle sweep over every Abort index is `uc-rules` `every_abort_of_the_flat_leg_ends_within_the_admitted_bound`
    (least slack 1 tick, at index 63). `k₀` near `u64::MAX` runs on the fixture's Golem (`N` 1,158, `T_cool` 864) to
    its arrival and `QT_READY` at `u64::MAX`. `calibration_ppm` at the largest requirement runs 61,441 ticks to
    10⁶ ppm through the host's publication.
- **Code review r2** (Astra, `out/review/f6pr2-astra2.md`; 7 P2, 2 P3; no rule changed):
  - *A cut leg's drop-out in constant time* (finding 1). Stage 6 took `u_abort = d(cut − 1)` from `Plan::abort_speed`, which
    re-sums the ramp (16,000 speeds for a cut at 16,000 on the falling profile, uncounted). It now forms it from the
    retained `w = Wc(cut − 1)` (`Plan::abort_speed_from`: one closed-form speed and two divisions), and stage 6's
    operations enter the counters; the drop-out tick is within the braking segment's bound (2 speeds, 6 divisions).
  - *The corpus lines join events by incarnation* (finding 2): `uc_conformance::quantum_event_lines` matches entity and
    generation, prints the generation, and says when the incarnation has no surviving row (bot output only; no golden
    changes).
  - *Restore-equal against the original* (finding 3): the rules' round trips step the original world as the reference;
    the C-ABI sweep restores at every boundary through both paths (the same session and a fresh one) and compares §8.2's
    views, the watermark, every lane's receipt, the receiver's cursor and the empty transient arrays at `K`, then the
    whole publication at `K + 1`.
  - *The real route's fifth assertion* (finding 4): `N` from the prepared drive and the binary64 route length by an
    implementation of §6.4's law apart from the rules (`uc_conformance::quantum::plan_ticks`), required the same 1 mm
    either side; the last Transit publication's `arrival_tick` and the arrival's header tick both equal `k₀ + N − 1`.
    `check_determinism.ps1` now expects five route assertions.
  - *Encoding 4's vectors* (finding 5), the Gladius and C2 plan witnesses (finding 6), the route verifier's recorded
    bundle path and digest (finding 7) and its checked placement index (finding 8), and the live expired-thrust batch
    (finding 9) are tests or witnesses as §8.1, §8.2 and §12 describe them.
- **Code review r3** (Astra, `out/review/f6pr2-astra3.md`; 7 P2, 3 P3; no rule changed, two verifier bugs):
  - *The arrival-tick oracle in big integers* (finding 1): `plan_ticks` doubled `K · G` in `i128`, which overflows on an
    admitted leg (`D` = 2⁴⁶, `E` = 0, `A₁` = 128,849,018,879, `A₂` = 1, `L` = 1.86 × 10²⁰ s-units, `N` = 2,410). It now
    works in `num-bigint` (not the rules' 256-bit helpers) and rounds half away from the quotient and remainder.
  - *The spawn facing a marker directly behind* (finding 6): the shortest-arc quaternion is zero there, which
    `UC_CREATE` reads as the identity; the antiparallel direction takes the canonical 180° turn about +Z.
  - *Tests through the ABI* (findings 2, 3, 4, 7): whole-call exhaustion for `uc_step` and `uc_run_corpus` with room for
    one tick; malformed checkpoints and a self-consistent Transit checkpoint through a third destination's sphere refused
    by `uc_restore` with the receiver unchanged. That checkpoint is the moving moon's leg restated `N` ticks later, so
    that the departure's `q(k₀ − 1)` is the arrival tick's (the moon's sphere covering `A`): the same plan, pose,
    remainder and progress, the control one tick later clear; with the restore-time obstruction check removed it is
    accepted, so the test catches that regression. The 216,000-tick sweep compares §8.2's full set at `K` and the whole
    publication at `K + 1`; a v3.2 reader is served with a sentinel past its prefix.
  - *Witnesses and scripts* (findings 5, 8, 9, 10): `quantum drive golem|gladius|c2` (`k_min` 391, 391, 559, the cosine
    limits 996,195 and 990,268; the archive's F2 timing fields on the fixture's calibration values, which all three
    share); `check_determinism.ps1` passes the record's `bundle.pack`; the clearable arrival's recovery tick is asserted
    unevented; the spatial-work comparison runs at 0 and 1,000 ships in transit.
- **Code review r4** (Astra, `out/review/f6pr2-astra4.md`; 9 P2; one rules bug, no rule changed):
  - *§9's coordinate cap on exact coordinates* (finding 1): the cap was decided on the µm-rounded `S`, `M`, `A` and
    sphere centres, so a coordinate up to 1,800 s-units beyond `2⁶¹` µm rounded back to it and was admitted at Engage
    and on restore. It is now decided on the exact s-unit values (`|c| ≤ 2⁶¹ × 3,600`); relevance and obstruction keep
    the rounded points, as §6.2 states. Corpus and real-route witnesses are unchanged (no admitted leg came near the cap).
  - *The real route's position bound* (finding 2) is derived, not a flat 6 mm: F5 §2.4's `11 · 2⁻³¹ |d| + √3/2` s-units
    for the carried offset `|d|`, plus `ε_A`, plus 8 ulps of the oracle's own binary64 coordinates: 5.40 mm at Hurston.
  - *Tests* (findings 3–9): the route-length bound in big-integer fixed point with the axial `Δ = 2⁷³` witness; the
    rotated finite-range witness through Engage (3, then departure) and restore (614 refused, 615 accepted) with the ship
    facing the route; §8.2's positive historical case (an `origin_pos` the rotated link carries to the same `start`; the
    placement is nudged by a few s-units to a point that has such a neighbour, since a 53.13° link separates most);
    forged states kept and stepped (`v₀ = 1` to its arrival and exact exit velocity, the forged Cooldown to `QT_READY`);
    a non-zero latch at the last Transit publication; the surface-only Cooldown beside a non-surface control; 2,000
    admitted ramps through every increment; and the corpus's arrival row and drop-out points compared exactly.
- **Code review r5** (Astra, `out/review/f6pr2-astra5.md`; 3 P2, 1 P3; no rule changed):
  - *The header's refusal tag* (finding 1): `UC_QUANTUM_REFUSAL_TAG` was the `int` 21, so the documented
    `(UC_QUANTUM_REFUSAL_TAG << 32) | code` shifted a 32-bit operand by 32 (undefined in C and C++). The Rust constant is
    the literal `21u64`, which cbindgen emits as `21ull`; the header's trailer asserts `((UC_QUANTUM_REFUSAL_TAG << 32)
    | 1) == UINT64_C(0x0000001500000001)` beside its layout assertions, and its preamble names the tag. No C++ consumer
    in the game shifts the tag.
  - *Tests* (findings 2, 3): review r2's short diagonal and a diagonal just above 2²⁰ flown through Engage from exact
    s-unit starts (§12 "Placement"), on the route fixture's station destination with a 1 µm arrival radius and no
    obstruction sphere (13; `QT_DEPARTED` with `L` = 1,048,577); the 120° step from positive progress; `QT_CALIBRATED`
    again after the 1,000 km twin's requirement rises (moved from 200 km to 600 km along its aligned line).
  - *The arrival witness's route length* (finding 4) is `|A − (M + d)|`; the `radius-1um` line prints `L=1` (it printed
    13, `|A − d|`), and the axis and diagonal lines change with it on both targets.
- **Code review r6** (Astra, `out/review/f6pr2-astra6.md`; 3 P2; tests only): Engage's `v₀` clamp at both boundaries
  (body-forward −1 and `E_v + 1` depart with `v₀` 0 and `E_v`, step and restore; each side's removal fails the test);
  the public `World::environment` query in Transit on a same-frame leg inside the planet's atmosphere (the vacuum, no
  spatial work; the Transit check's removal fails it); and §12's next-tick witness with its explicit zero demand,
  frame and both epochs equal to the arrival publication and no quantum event, for both child-grid forms and the
  same-frame and moon arrivals.

## Design review

| Round | Reviewer | Findings | Outcome |
|---|---|---|---|
| 1 | Terra (`out/review/f6-brief-terra1.md`) | 12 (6 P1, 5 P2, 1 P3) | Revised (r2). **1** the radius test exact in s-units (256-bit), `A` by a shifted construction with a derived bound `ε_A` ≤ 10 s-units, `L` by a shifted root, diagonal, 1 µm and boundary tests (§6.1). **2** `R = 0` defined (`c₀ = q = q₊ = 0`); `N < 2³²` and `k₀ + N − 1 + T_max < 2⁶⁴` refused at Engage before narrowing; slowest-drive and tick-overflow tests (§6.4, §9). **3** the cut recorded against the kept original plan, the effective plan and `u_abort` derived, an immediate drop-out at `index = 0`, aborts only before braking (so a cut never reaches `A`), restore at each abort boundary (§6.6, §8.2). **4** stage 2 skipped for ships in Transit, queries answer the vacuum, the counters cover the whole ship tick (§6.5, §7.3, §12). **5** tagged refusal results `(21 << 32) \| code` and the checkpoint validator amended with them, restore and lane-recovery tests (§8.1). **6** no latched calibration: Engage rechecks the current requirement (3) and angle (new code 18) at stage 1; admission `min ≥ 1` and angles `≤ 90°`; every `cos` band defined (§4.4, §5.2, §9). **7** separate success (`QT_ARRIVED`, one increment) and failure (`QT_DROPPED`, none) contracts; F5's later crossings unevented; permanent (exhausted epoch) and clearable (depth limit) cases tested separately (§7.2). **8** peak over every emitted displacement; Appendix B and §6.4 corrected (the 30 km leg peaks on its plateau) and recomputed by an independent implementation; the bounds measured over 3,000 routes and gated with margin (§6.4). **9** every transition's set fields (§4.3); restore validates identity, geometry, plan, cut, timing and progress, with malformed-field tests; the transit velocity made recomputable (§6.5, §8.2). **10** the arrival's grid membership checked on the carried position for every body on the path, admission with F5's 1 m band against every body ancestor, nested arrivals as one crossing, equality and moon cases (§7.2, §9). **11** the obstruction sphere centred on the body's origin (as the client), several destinations per frame admitted (largest radius), the calibration latch removed; §13 and §14 give every declared rule a row, a consequence and its test. **12** `UcQuantum` is 104 bytes everywhere; the PR 2 amendment to F0 no longer depends on owner question 1 (§15) |
| 2 | Terra (`out/review/f6-brief-terra2.md`) | 8 (1 P1, 7 P2) | Revised (r3). **1** Abort needs `cut = 0`; a second Abort is refused (new code 19, or 15 once an `index = 0` Abort has dropped out), so a cut is never replaced; tests in one batch and on later ramp and braking ticks (§4.3, §4.4, §6.6). **2** an `index = 0` Abort settles the ship for the rest of the tick: stages 2–6 skip it, it is published at `S`, ordinary from the next tick; the mark never survives a tick (§6.6, §7.3). **3** stage-two speeds rounded cumulatively (`E_v + K G(j) ÷ H`, accelerations their differences): the end is exactly `D_v` and every acceleration non-negative for rising and falling profiles, proved (`G` increasing, rounding monotone) and rechecked by a third independent script on review r2's profile (last acceleration +1,018, not −122) and 2,000 random profiles; one exact 256-bit `mul_div` added (§6.4, §11). **4** the route length's absolute bound `2^τ (1 + √3)` and its relative bound stated separately; routes with `L < 2²⁰` s-units refused, so `L` is within one ppm; review r2's short diagonal refused (§6.1, §9). **5** the stage-3q sample (requirement, cosine, delay and obstruction bits) stored in the quantum state and published from it; zero without a target; restore range-checks it; publication after restore and in every untargeted state tested (§4.1, §5.2, §8.1, §8.2). **6** the checkpoint contract narrowed to the self-describing representation, which is all a saved receipt can show; the command kind is the executor's property, tested at execution (§8.1, §12). **7** the delay compares `k − target_tick` (a difference); every tick and counter sum is listed with why it cannot overflow (§5.2, §9). **8** the plateau remainder placed in symmetric pairs plus the centre: exactly symmetric except one v-unit at the centre when `c₀` is even and `R` odd (no symmetric split exists then), and the test asserts exactly that; `a_max` defined over the ramp accelerations next to the half that exist (§6.4). **Sweep:** unchecked tick sums (the table in §9); state from unsaved samples (the stored sample; the settled mark tick-local; every displacement from the tick's number, no running speed kept); rules assuming empty fields (§4.3's list); residuals left to one tick (§6.4's list). Appendix B recomputed |
| 3 | Astra (`out/review/f6-brief-astra3.md`) | 16 (3 P1, 13 P2) | Revised (r4); Astra reproduced round 2's seven Appendix B rows and confirmed its resolutions. **1** one drop-out rule, `index = N_eff`, at once in stage 1 when the cut leaves no tick; under the new law only `index = 0` can, and an Abort whose leg could end on an already-published tick is refused (`2 · index < N`; the 37.5 m case: `N` = 2, refused at `index = 1`) (§6.6). **2** `UC_EVENTS_PER_TICK_MAX` = 3 × 128 + 2 × 65,536 from every event source; the validator and a pre-tick exhaustion check use it (§8.1). **3** the progress bound is a checked `u128` product, overflow being refusal 13; a case above 2¹²⁸ tested (§9). **4** the plateau law replaced: the law's shortest covering whole-tick leg scaled by `κ = L ÷ T ≤ 1`, floored cumulative positions mirrored, so no step below the ramp's end, never faster than the law, symmetric but for one v-unit; Appendix B recomputed by a fourth independent script (§6.4). **5** the peak is the largest emitted displacement; the tolerance scoped to routes of 1 km to 40 Gm, the three drives and `v₀ ≤ min(E, 300 m/s)`, reported elsewhere (the 1.5 m moving departure: 45 m/s for two ticks); `D = E` defined in the oracle as a zero-duration stage two (§6.4, §12). **6** the settled incarnation: later Thrust and Reframe `DENIED`, quantum orders find Cooldown, Destroy and a same-id Create give a new, normally stepped incarnation (§6.6, §4.4). **7** restore requires `1 ≤ cut ≤ index` and `1 ≤ departure_tick ≤ K` (§8.2). **8** a failed carry makes the sample unavailable (bit 2), progress unchanged and no event, Engage refused 20, restore validated (§5.2, §8.2). **9** admission requires the in-band step at `c_process` to round to at least 1; the publication's `10⁶ × calibration` in `u128` (§5.2, §8.1, §9). **10** surface destinations (a frame strictly below a body frame, a frame-tree rule) refused by PR 2 from any route frame, so PR 2 is the same under either owner answer (§6.1). **11** same-frame arrival: one `QT_ARRIVED`, zero epoch increments, tested apart from the crossing case (§7.2). **12** every `UcQuantum` field from stored state; zeros outside Transit; `phase` and `speed_mm_s` name the tick just moved (§8.1). **13** generic subject outcomes keep result 0; the validator accepts any valid create's id, including `(21 << 32) \| 1` (§4.2, §8.1). **14** kind 6's heat indices in the LIVE declaration order (`preRampUp, rampUp, inFlight, rampDown, postRampDown`) and the effects' indices, both enumerated and tested (§3). **15** a target beyond `jumpRange` refused (21), declared against the client's partial jump; calibration during spooling recorded as the client's registered default and gated by the route's 391 vs 619 departure (§2.4, §5.2, §6.1). **16** the impossible tests replaced: a second Abort in the same batch and on the next (braking) tick; F0's cost exit asserts zero spatial operations before arrival and a per-segment bound independent of distance and speed (§6.5, §12). **Sweep:** products formed before their checks (§9's list); states one batch reaches (§4.4's list); restore checks that admit a future state (the cut, the departure tick); "last value" publications (§8.1: all from stored state) |
| 4 | Astra (`out/review/f6-brief-astra4.md`) | 14 (3 P1, 11 P2) | Revised (r5); Astra matched all eight Appendix B rows, the fixture's aborts and the arrival at tick 1,548, and confirmed the plateau fix. **1** surface destinations by the client's own `onParentSurface`, carried in **world schema 3** (PR 1, amends WP-F3), not by the frame tree: Lorville refused, a moon accepted, tested from inside the planet's frame with a fixed moon marker (§3.1, §6.1). **2** `UC_EVENTS_PER_TICK_MAX` = 3 × 128 + 3 × 65,536 = 196,992, adding one registrar transition per ship; tested in a bound session (§8.1). **3** the headroom is checked when deciding to start a tick; the validator accepts any completed state, which restores, publishes and refuses its next step (§8.1). **4** the error bounds derived from the floors: interior moves (−1, 1), the middle move [0, 2), accelerations (−2, 2) and (−3, 3) at the middle (the fixture's tick 388: +1.934852, reproduced by a fifth script); the braking after a cut carries the ramp's jitter, no strict monotonicity claimed (§6.4, §6.6). **5** every tick-number expression in `u64`, `N + 1 − n` as `(N − n) + 1`; the longest leg restored either side of its midpoint and before arrival (§6.4, §12). **6** restore requires zero calibration in Idle, without a target and while the delay is pending, bounds it by the elapsed ticks, and bounds `cooldown_end − K` by `T_cool` (§8.2). **7** restore re-runs the radius, range, surface and obstruction tests at `q(departure_tick − 1)` (§8.2). **8** the arrival continues F5's entry loop below the destination's frame and commits into the deepest containing body grid, still one crossing and one event (§7.2). **9** F1's lookup and fence come first: a pre-departure fence is `STALE`, Destroy keeps F1's occupied-ship rule; bound-session foreign pilot and lease handoff in transit tested (§4.4, §12). **10** the actuation summary zeroed at departure, so the settled tick never republishes old thrust (§4.3, §7.1). **11** the Abort cutoff is the start of braking (`index < h + c`), with the cut proof redone; the 10 Gm cruise accepts 1,800 and 2,840 (§6.6). **12** the distance divides by `3_600_000_000.0`; the requirement tested unsaturated at half range; the range tests use a station destination (999 km admitted, 1,001 km refused) (§5.2, §6.1, §12). **13** executable tests: a turn by the previous tick's angular demand, `Thrust, Engage` against `Engage, Thrust`; the radius predicate with `(R + 1, 0, 0)` and `(R, 1, 0)`, apart from Engage (§12). **14** the Golem's extracted `jumpRange` bits `0x7f7ffffd` pinned in the fixture and the archive test, `f32::MAX` kept as a synthetic witness (§1, §3, §11) |
| 5 | Astra (`out/review/f6-brief-astra5.md`) | 12 (3 P1, 9 P2) | Revised (r6); Astra reproduced all eight Appendix B rows, the fixture's aborts and the arrival at tick 1,548, and confirmed round 4's resolutions. **1** restore checks the cut by the Abort's own predicate, `cut − 1 < h + c`, not the old midpoint test; the 10 Gm cuts at 1,800 and 2,840 round-tripped after their first braking move (§6.6, §8.2, Appendix B). **2** `T_abort` from `min(u_abort, D_v)`, clamped before rounding as the client clamps, so `T_abort ≤ T_cool` and `T_max = T_cool`; review r5's flat drive (`d(63)` = 60,001 > `D_v`) gated at an ordinary tick and at the admission boundary (216,000, not 216,004) (§5.3, §9, §12). **3** PR 1 amends F10's `scenario-verify` and its contract to require `vehicle, flight, quantum` under one record name, with tests for a missing, misidentified or duplicated quantum section (§3.2, §15). **4** the arrival's epoch rule compares `F` with the final containing frame `G`, not `D`: `F = D` = a planet with the endpoint in its moon's grid increments both epochs once; tested beside the zero-increment same-frame case (§7.2). **5** the existing ABI kept: the arrival publication has the frame `G`, `destination` 0 in Cooldown and one `QT_ARRIVED`; the last Transit publication names the destination; a stored arrival destination left to F7 (§8.1, §17). **6** the watermark measured by source in a bound session (no checkpoint there: `UC_UNSUPPORTED`), its round trips and the final-headroom case in an unbound offline session (§8.1, §12). **7** restore bounds the spool by its ticks (`1 ≤ spool < spool_ticks`, `spool ≤ K`; `K ≥ spool_ticks` when Spooled), calibration by the ticks after the delay and inside the spool, and the departure by `k_min = 1 + max(spool_ticks, delay_ticks + ⌈min_ppm ÷ step_max⌉)` (Golem 391, the route's own departure), with a forged early departure refused (§8.2). **8** the frame-tree surface wording removed from §4.4 and §18: refusal 11 and PR 3's eligibility read `on_parent_surface`, PR 3's zone check applies only to a destination already classified as surface (§4.4, §18). **9** refusal 21 exact in s-units against `⌊(jumpRange × 3.6 × 10⁹)²⌋` from the f32 bits; the 1,000 km boundary and one s-unit either side tested (§6.1, §9). **10** F5's frozen gate migrated: a test-only encoding-3 projection (quantum state asserted created, then dropped), `NEW_IN_F6` classified, PR 1's run frozen and every other case compared; the route fixture `route.json` added as a third built-in corpus content (§12, §15). **11** the longest leg checked by checkpoints built from the oracle's state: a 16-tick window across its midpoint against the closed form, and a separate restore at `N − 1` stepped to the actual arrival (§12). **12** the real-route bot asserts the bundle's Hurston frame, each epoch exactly one above the last Transit publication, and the position against an independent oracle on the arrival tick, on both targets (§12). **Sweep:** execution and restore predicates (one predicate per rule, §8.2: the cut, refusals 10–12 and 21, spool, calibration, `T_abort`, `k_min`; the restored velocity and `speed_mm_s` use the effective plan's move after a cut); events counted without their effects (§12's event table, applied to tests, corpus lines and the bot). Recomputed by a sixth independent script (Appendix B) |
| 6 | Astra (`out/review/f6-brief-astra6.md`) | 10 (2 P1, 8 P2) | Revised (r7); Astra reproduced the eight plans and peaks, both late-cruise drop-outs, the cooldown clamp, the maximum-length plan and the Golem's departure at 391 and arrival at 1,548, and confirmed round 5's resolutions. **1** the route bundle is assembled as F3's `world_frames_tests.rs` assembles `world.json`'s: the ship's three sections, `env/station.socpak`, `env/hangar.socpak` with the landing area's `Pad` pose, the route world; gated through `Content::new`, `uc_create` on its digest and a corpus replay (§12). **2** events are asserted where their effect is observable: at the emitting stage in rules tests (after that command's `World::apply`, or after `World::advance`), and in the corpus and the bot as the tick's ordered events plus its final state (an Engage publishes Transit at `index` 1 after the 24.96 m first move; Engage, Abort, Destroy leaves no row; an Abort at `index = 1` drops out in its own tick); arrival assertions stay on the arrival publication (§12). **3** `route.json` replaces the station's sourced placement (pivot 1,289,044,655.1552 m off-axis) by an axial synthetic one, 1,289,044,655 m from the planet on −X with identity orientation, and fixes the spawn (+1,000 m, 0, 0) in it; `L` = 1,287,993,655 m recomputed from the transforms (`σ = τ = 1`, `A` exact), and the fixture row, peak and timeline reproduced (§12, Appendix B). **4** the arrival's runtime containment check is authoritative for every chain; the 1 m margin is the client's design rule, sufficient for spinning-link chains (the route) but not for static rotated links at large offsets; Astra's static-chain construction tested as a `QT_DROPPED` (§7.2, §9, §12, §13, §14). **5** the impossible double-equality fixture replaced by a moon destination at its own margin with the planet's clearance asserted, a planet destination at equality, and F5's moon-to-planet layout bound at equality tested on its own (§12). **6** refusal 10's and 21's bounds come from F4's position span (`|dᵢ| < 2⁸⁶`), since both precede §9's coordinate check: the range sentinel is 2⁸⁷; `jumpRange` = 2⁴⁵ m with a marker 2⁴⁶ m away is refused 21, not 13; `A` defined for every admitted `d` (§6.1, §9, Appendix B). **7** restore checks what the stored sample decides: zero progress after an eligible warning-angle reset, `min(step, requirement) ≤ calibration ≤ requirement` after an eligible in-band step; zero actuation in Transit; legal stalled, unavailable and obstructed samples with progress restore (§8.2, §12). **8** one comparison, **restore-equal**: at the restored tick the state hash and parts, frame and entity views, `UcQuantum`, `UcMotion`, `UcActuation`, watermark and recoverable lane receipts; the new revision and empty transient arrays asserted on their own; whole rows from the next tick (§8.2, applied everywhere). **9** `arrival_tick` read from the last Transit publication and the arrival tick from the header (the arrival's `UcQuantum.arrival_tick` is 0); corpus and bot positions compared as full signed coordinates `i128(pos_mm) × 3_600_000 + s_um3600` (§12). **10** a tagged `DENIED` restores only on a non-zero lane with `1 ≤ generation ≤ u32::MAX`; both impossible receipts tested beside the applied-Create collision (§8.1, §12, §13). **Sweep:** witnesses the system cannot produce (s-unit placements start from a restored state, §12 "Placement"; the `cos_ppm` witness at 2⁸⁵, not 2⁸⁶, beyond F4's span; the grid-edge case limited to a spinning-link chain); assertions on cleared fields (`arrival_tick` and the destination on the last Transit publication; the cut of an Abort that drops out in its own tick). Recomputed by the extended sixth script (Appendix B) |
| 7 | Astra (`out/review/f6-brief-astra7.md`) | 11 (1 P1, 10 P2) | Revised (r8); Astra reproduced every number again (the eight plans and peaks, the fixture's first move, both late-cruise drop-outs, the maximum-length plan, `L` = 1,287,993,655 m, departure at 391, arrival at 1,548) and confirmed round 6's resolutions. **1** restore applies this tick's reset, stall or capped in-band step to the bound `(n − 1) × step_max` on the progress before it, so on review r7's drive (`rate` 60 per s, `min = max` = 1, `c_process` = 500,000) the first eligible tick admits 500,000 and refuses 1,000,000 (§8.2, §12). **2** the arrival guarantees membership at `q(k)` for the arrival position only; from `k + 1` F5 applies to the moving ship; a moving exit (one `QT_ARRIVED` at `k`, an unevented F5 exit at `k + 1`) tested beside the at-rest cases (§7.2, §12, §14). **3** the static-rotation drop-out runs on its own synthetic world (a body with no child and `R_out` ≤ 1,050,001 m below a static frame with the station quaternion), which must pass `Content::new` before `QT_DROPPED` is asserted (§12). **4** the city-side moon Engage is the surface-classification witness and is refused 12 (its path crosses the planet's obstruction sphere); the nested arrival starts on the moon side at planet-frame (0, 0, −1,600 km) facing +Z, `A` at −1,400 km (§12). **5** an `index = 0` Abort is asserted inside its one `World::apply` (event order, settled, Cooldown, the ship at `S`), never `cut = 1`; a surviving cut is checkpointed at the tick before, at the Abort's own tick (`index = cut`, the first braking move made; at original `index = 1` already Cooldown) and after (§12, §8.2). **6** the route bundle gains a second ship, ordinal 1, the Golem's drive with a zero delay (`k_min` 319), used by `quantum-calibration` for the same-tick retarget step; the Golem stays the route witness (§12). **7** a restore's cursor is the receiving session's (its epoch, its revision + 1); every round trip runs same-session and fresh-session restores, compared on canonical state and replayed records, not cursors (§8.2). **8** at `K = k_min` a Cooldown is bounded by the `index = 0` Abort's `T_abort(E_v)` (Golem 1 tick: the legal end 392, the forged 391 + 864 refused) (§8.2, §12). **9** `UC_QUANTUM` admission requires header `frame` and `frame_epoch` zero, tested at submission and in a checkpoint's pending queue (§4.2, §15). **10** the publication-edge witness uses `maxCalibrationRequirement` = 1,125,899,904 (an f32; 1,125,899,904,000,000 ppm ≤ 2⁵⁰), the next f32 1,125,900,032 refused at admission (§12). **11** row F6-6 separates the bounds before §9's coordinate check (`Σ dᵢ²`, `range2_s` < 2¹⁷⁴) from those after it (`L`'s shifted squares, the obstruction predicate) (§10). Recomputed by the extended sixth script (the f32 neighbours, the Golem's `T_abort(E_v)` = 1, review r7's calibration example) |
| 8 | Astra (`out/review/f6-brief-astra8.md`) | 8 (1 P1, 7 P2) | Revised (r9); Astra reproduced the plans, both late-cruise drop-outs and the 391 → 1,548 timeline, and confirmed round 7's resolutions. **1** the leg stores its departure inputs (origin frame, position and orientation; 324 bytes a leg), restore re-runs Engage's pose-dependent steps from them (7, 8, 9, 18, 20, the departure carry) and reproduces the requirement `R_dep`, and the departure must be no earlier than `k_dep = 1 + max(spool_ticks, delay_ticks + ⌈R_dep ÷ step_max⌉)`: the Golem with a 1,000 km range and the marker 1,000 km away, 391 refused and 691 admitted (§8.2, §12). **2** a Cooldown is bounded by what can have ended by `K` with the asset's own drive: `T_cool` once an uncut leg can have finished (`e + 1 ≥ N_min`, `N_min` from `v₀ = E_v` and `L = 2²⁰`), else `T_abort` at the `v₀ = E_v` ramp's speed after `e` ticks; the slow drive (`N_min` 64) allows 7 ticks at `k_min + 1`, not 864 (§8.2, §9, §12). **3** the terminal Abort-tick publication is the case `N_eff = i + 1` (also a cruise Abort with `h = 1`: the flat leg's `i` = 3); an Abort on the next tick gets 15 there and 19 while braking continues; a second Abort in the same batch still 19 (§4.4, §12). **4** the obstruction endpoint test is never skipped: `A` strictly inside any sphere is refused 12 even when that sphere contains `S`; the segment test keeps the departure exception; the offset-marker case tested (§6.2, §12, §13, §14). **5** the arrival guarantee covers the body grids the arrival tested, at `q(k)`; non-body (station) grids are no membership rule; a return-to-station arrival tested; the next-tick witnesses arrive at rest, latch no demand, hold on `k + 1` and keep 1 km from every boundary F5 tests (§7.2, §12). **6** distinct-actor handoff in an unbound replay (B's Abort applied, A's stale); through the bound ABI, foreign-actor rejection and release and reacquisition by the configured actor (old epoch stale, new applied) (§4.4, §12). **7** inclusive bounds where integers attain them: `|d′ᵢ| ≤ 2⁶²` and the shifted squares `≤ 3 · 2¹²⁴` (σ and τ), µm differences `≤ 2⁶²`, `|A − M| ≤ R + ε_A`; both extremes added to the oracle (§6.1, §9, §10, §12). **8** the cooldown restore gate is linear: one uninterrupted timeline, the short form of restore-equal (the state at `K` and the tick `K + 1`) at each checkpoint, full suffix replays only at the cooldown's entry, its last tick and the Idle transition (§8.2, §12). **Sweep:** restore bounds from a fixed drive or geometry (now every bound is the asset's and the saved geometry's, and what restore cannot re-run is listed as range-checked: 14's epochs, `v0`, the sample's requirement and cosine); strict bounds that integers attain (the shift magnitudes and sums, the µm differences, `|A − M|`, `H`); the plan's `P(i)` stated as the sum of moves `1 … i`, which the extended script had got wrong for `v₀ ≠ 0` (Appendix B unchanged) |
| 9 | Astra (`out/review/f6-brief-astra9.md`) | 7 (2 P1, 5 P2) | Revised (r10); Astra reproduced the plans, both late-cruise drop-outs, 391 → 1,548 and the 691 finite-range departure, and confirmed round 8's resolutions. **1** `origin_frame` is the registry root `0` or a content frame (F1 keeps the root apart); a root-to-station leg checkpointed after its first move replays through arrival, restore-equal in both restore paths (§8.2, §12). **2** restore validates representation first: `origin_q` canonical before `matrix()`, `origin_pos` and `start` in F4's range before any carry, `1 ≤ departure_tick ≤ K` before `departure_tick − 1`, `origin_frame` a frame; recomputation uses only validated inputs and the recomputed `L`; each malformed input refused through `uc_restore` (§8.2, §12). **3** the early-cooldown bound uses the actual finish condition `N_eff(i) − 1 ≤ K − k_min` with §6.6's ramp and cruise branches (`i_max(e) = max(min(⌊(e + 1) ÷ 2⌋, top_E), e + 1 − top_E)`) and defines `v_E(i) = D_v` past the ramp's top; the slow drive's bound is 1, 7, 7, 14, 14 at `e` = 0 … 4 (14 refused at `+2`, admitted at `+3`), the flat drive (`top_E` = 1, `N_min` = 18) `T_cool` throughout (§8.2, §12, Appendix B). **4** of refusal 14 restore repeats exactly the pose carry, the carried position's range and the link checks; the carried velocity's range, the final angular rate, the depth limit and epoch exhaustion are listed as not repeated (§8.2). **5** while the pilot epoch is 0 the quantum state must be the created one; Cooldown (and Transit) need a PR-2-eligible destination in the bundle; a departed pilot's released seat keeps a positive epoch and its leg restores (§8.2, §12). **6** both obstruction tests are of the departure snapshot `q(k₀ − 1)`; the arrival does not re-test (Declared); a moving-moon test asserts the arrival inside the moon's obstruction sphere with one `QT_ARRIVED` and refusal 7 at the next Engage (§6.2, §12, §13, §14). **7** the corpus covers only what its content and millimetre placements produce: the ramp Abort at `i = 1` and the late-cruise cuts on a 10 Gm leg placed beyond the planet on +X; a third ship with a 1,000 km range for refusal 21; 14's forged states, 20's extremes and the permanent refused arrival stay rules tests; the `h = 1`, `i = 3` terminal cruise Abort is a separately named cross-target synthetic test (§12). **Sweep:** stored historical values used before validation (the departure pose and tick, `start`, `length` never a divisor); states the saved session proves unreachable (pilot epoch 0, Cooldown without an eligible destination); corpus cases the content cannot produce (the terminal cruise Abort, refusal 21, the axial 10 Gm leg through the station's sphere, 13 by placement, the permanent refused arrival) |
| 10 | Astra (`out/review/f6-brief-astra10.md`) | 7 (1 P1, 6 P2) | Revised (r11); Astra reproduced every number again, the slow drive's 1, 7, 7, 14, 14 included, and confirmed round 9's resolutions. **1** restore requires `epoch == 0 ⇒ holder == 0` (amends F4's restore checks); the forged `(holder A, epoch 0)` pristine ship refused beside the legal vacant, positive-epoch pilot whose leg continues (§8.2, §12, §15). **2** the early-cooldown speed is `min(v_E(i_max), D_v)`: an Abort-eligible ramp move is interior, `d(i) ≤ W(i)`, and a cruise move is clamped; `e + 1 ⊖ top_E` saturates; the slow drive with a 3,000 s cooldown allows 1,500 at `k_min + 1` (1,501 refused; the old bound gave 1,502), attained at `L` = 1,056,000 (§8.2, §12). **3** a transiting ship's membership and own-frame epochs are equal, and at least 2 when `origin_frame ≠ route_frame`; the station-to-star checkpoint with both at 1 refused, the root-to-station leg at 1 restored (§8.2, §12, §15). **4** Cooldown needs a non-surface destination the drive can reach: unbounded range or `range2_s > R_s²`; the 1 m-range drive with only a 24 km station refused (§8.2, §12). **5** the moving-moon witness asserts the arrival inside the sphere, then the receipts it can get: 4 during the cooldown and 3 after (flag bit 4 set, progress 0); refusal 7 is exercised by a ship calibrated outside that then enters, and the planet-sphere 7 test is rewritten the same way (a ship created inside never calibrates); §13 and §14 updated (§6.2, §12, §13, §14). **6** world schemas 1 and 2 keep their destination wire layout (the schema-3 destination is a new wire type); pre-PR-1 bytes with a destination decode exactly and re-encode byte for byte; the schema-2 refusal at session creation tested apart (§3.1, §12, §15). **7** within one ship, stage 3q runs and emits the cooldown, spool and calibration steps in that order; Target at 1 and Spool at 73 give `QT_SPOOLED` then `QT_CALIBRATED` at tick 390 on both targets (§7.3, §12). **Sweep:** a test whose witness the rules cannot produce (the planet-sphere refusal 7 from a ship created inside it) rewritten |
| 11 | Astra (`out/review/f6-brief-astra11.md`) | 8 (1 P1, 6 P2, 1 P3) | Revised (r12); Astra reproduced every number again and confirmed round 10's resolutions. **Restore policy adopted** (owner-directed; §8.2, §13, §14): restore accepts exactly the well-formed states (every field in range, every derived value equal to its recomputation) that are closed under stepping (any admitted command or autonomous progression leaves an accepted state, without overflow, panic or a broken invariant); it does not prove reachability, the writing host is trusted for history (Declared: a forged but well-formed checkpoint may publish a Cooldown no leg produced); the reachability-style checks already present stay because they are cheap and preserve closure, and none is added; the tests split into closure (every accepted state stepped one tick restores again), historical inputs (range- or consistency-checked only) and ill-formed or derived fields (refused). **1** adopted (closure): equal membership and own-frame epochs on every live ship, the Transit minimum of 2 after a crossing kept; the forged Spooled `(1, 2)` refused, a station-to-star departure round trip restore-equal (§8.2). **2** declined: the Cooldown destination check from round 10 stays (cheap, content-only, closure-preserving), but its extension to the minimum route length is a new reachability check; a forged Cooldown for a drive whose range barely exceeds an arrival radius restores under the Declared policy and steps safely to Idle. **3** declined: a vacant pilot at epoch 1 on a Transit leg is well-formed and steps (the leg needs no pilot); it is a closure test. **4** declined: the stored sample is a historical record, range-checked; the publication is a function of stored state by design and may disagree with the next Engage, which recomputes; the next stage 3q replaces it; a closure test (§4.1, §8.2). **5** adopted: tests by class; `v0` is a historical input, −1 and `E_v + 1` refused, the in-range `v0` = 1 restores and supplies its exit speed; an `origin_pos` that still carries to `start` restores (§8.2). **6** adopted: §6.2 gives the moving moon's actual sequence (4 in its cooldown, 3 after), refusal 7 from a ship calibrated outside; the §13 path-obstruction row carries the departure-snapshot timing (§6.2, §13). **7** adopted: `uc_schedule` forms `next_tick` with `checked_add` and returns `next_tick = 0` ("none") at `u64::MAX`; the end-of-time test calls it (§8.1, §9, §12, §15). **8** adopted: the stage-two increment's bound is `(2n₂ − 1) min(A₁, A₂) + max(A₁, A₂)`, the smaller end of a linear increment; Appendix B's slow-drive line reads `T_abort(1,000)` (§6.4, Appendix B) |
| 12 | Astra (`out/review/f6-brief-astra12.md`) | 6 (5 P2, 1 P3) | Revised (r13); Astra judged the restore policy sound, reproduced every number again and confirmed round 11's resolutions. **1** the requirement adds `min_ppm` in integers after rounding the increment, in row F6-13, execution, restore and the oracle; review r12's 0.49 m witness (10¹⁵, not 10¹⁵ + 1) joins the cross-target gate (§5.2, §10, §11). **2** restore requires a latched demand's remaining hold `expires.saturating_sub(K) ≤ HOLD_MAX`, expired latches valid; 600 restored, 601 refused, the first model step after arrival obeys the demand (an F4 restore amendment, §8.2, §15). **3** publication serial exhaustion rolls the revision before any mutation, with a full baseline, refused only when the revision is exhausted too, so the final tick is reached; tested on its own; "every submission is `UC_LATE`" qualified to otherwise admissible submissions (§8.1, §9, §15). **4** `uc_step(n)` preflights the watermark for all `n` ticks, all or nothing, as it does the tick counter; the two-tick call at the headroom boundary is refused with the sealed tick, watermark, pending command and recoverable receipt unchanged (§8.1, §15). **5** refusal 11's fixed-marker test on its own: a star-frame ship aligned and calibrated toward a moving non-surface moon refused 11 unchanged, the same marker from the planet's frame admitted (§12). **6** the cruise-abort proof uses `d(n) ≥ ⌊κ D_v⌋ ≥ 1` per remaining cruise tick (the old `≥ κ D_v` is false on the flat leg: 56,842 against 56,842.21); §15's F4 row names every live ship's epochs (§6.6, §15) |
| 13 | Astra (`out/review/f6-brief-astra13.md`) | 5 (5 P2) | Revised (r14); Astra confirmed the round-12 changes and reproduced every number again. **1** every positions-only carry (calibration, refusal 7, the marker and obstruction centres, their restore re-runs) is F3's walk, `up_position` then `down_candidate`, not `World::carry_position`, whose motion carry checks `Ω × r`; the failed-carry test is paired with the 10¹² m in-range case, an available sample on both targets (§5.2, §12). **2** a restored latch needs a non-zero pilot and `1 ≤ latch.epoch ≤ ship.pilot.epoch`; the future `(B, 8)` latch on an `(A, 7)` ship refused, a legitimate older latch restores and stays inert across the handoff (an F4 restore amendment; §8.2, §15). **3** `uc_step(n)` preflights the tick counter, the watermark, the cursor (serial, or one available rollover) and a bound registrar's final tick for the whole call; each boundary tested with a command due on the first tick, the cursor, queue and receipt unchanged (§8.1). **4** the live worker handles exhaustion without `expect`: a terminal `UC_INVALID`, nothing scheduled after the final tick, the last publication readable; checked `tick + 1` in the debt reset and the registrar's pilot transitions; tested with injected boundary counters (§8.1, §15). **5** the settled tick's `UcActuation`: mode SCM, zero demanded and applied fractions, the pilot, entity and generation unchanged, before and after restore (§7.1, §12). **Sweep** (`ucsim`): `Host::publish`'s two `expect`s made unreachable by the pre-mutation checks and replaced by checked returns; `uc_stop` at an exhausted cursor records its receipts without publishing; restore's revision check already precedes replacement; the corpus runner's `tick + 1`, the admitted-demand and the fixture `expect`s are unreachable from these boundaries and left |
| 14 | Astra (`out/review/f6-brief-astra14.md`) | 4 (4 P2) | Revised (r15); Astra found no further restore closure break, confirmed the round 11–13 changes and reproduced every number again. **Counter exhaustion policy adopted** (owner-directed, Declared; §8.1, §9, §13, §14, §15), resolving findings 1–3: every entry point that would advance a session (`uc_step(n)`, the live worker, `uc_run_corpus`) checks, for the whole call and before any mutation (for the corpus runner before its first admission or output write), that completing it cannot exhaust the tick, the watermark, the serial (one publication kept for `uc_stop`) or a bound registrar's final tick; a refusal leaves everything unchanged and makes the session terminal through F1's existing path, with no further promise. The final-cursor revision rollover, `uc_stop`'s non-publishing fallback and the live worker's separate exhaustion contract are removed; `uc_schedule`'s checked addition and its trivial `next_tick = 0` remain, as do the checked `tick + 1` in the debt reset and the pilot transitions. Tests: one refused call per counter, the checkpoint encoding, queue and output byte-identical, the session terminal. **4** adopted: the positions-only walk applies `position::in_range` after each upward link, as F3's does; the nested-carrier case (out of range at the first ancestor, in range at the body) gives an unavailable sample, preserved progress and refusal 20 (§5.2, §12) |
| 15 | Astra (`out/review/f6-brief-astra15.md`) | 3 (3 P2) | Revised (r16); Astra judged both policies sound, found no closure break, confirmed rounds 11–14 and reproduced every number. **1** an obstruction sphere whose per-axis extent is disjoint from the segment's bounding box (on §6.2's rounded µm points, in `i128`) is discarded before §9's 2⁶¹ µm centre cap and skipped by §6.2's tests, identically on restore; the route fixture gains a remote destination at `2⁶¹ + 1` µm on the star frame's X axis, and the fixture leg keeps its plan, arrival tick, frame and single `QT_ARRIVED` (§6.2, §9, §12, §13). **2** the live worker's exhaustion check runs under the host lock before the scheduler's `last_tick_lateness_ns` store; the test seeds lateness and asserts it survives with the sealed tick, the pending count and terminal `UC_INVALID` (§8.1). **3** the event contract is at most one ordinary event per command, the expired live `UC_THRUST` keeping its `STALE` receipt and no event; a tick with an expired thrust and an Engage checks the receipt, the ordered events and the exact watermark increment; the 196,992 ceiling holds (§8.1) |
| 16 | Astra (`out/review/f6-brief-astra16.md`) | 2 (2 P2) | Revised (r17); Astra judged both policies sound, found no further closure or exhaustion failure, confirmed rounds 11–15, reproduced every number, and found PR 1 ready to proceed. **1** calibration and Engage measure in the route frame the departure uses: the ship and the marker walked up to `F`, the orientation composed up as the departure composes it, so the sampled angle and distance are the planned leg's and no transposed rotation enters; per-link availability unchanged; Astra's witness (quaternion `(0, 0, 480191942, 960383884)`, marker at `(6 × 10¹¹, 8 × 10¹¹, 0)` m, the ship facing away, once read `cos_ppm` 10⁶ with the marker 744 m behind) gated at sampling, at Engage (18) and on restore (§4.4, §5.2, §8.2, §12). **2** the exit velocity's reference is the final containing frame `G`, in §7.2, the register and §14; an off-axis spinning-moon arrival checks the published velocity in `G` and its carried value in `D` (§7.2, §12, §13, §14) |
| 17 | Astra (`out/review/f6-brief-astra17.md`) | 3 (3 P2) | Revised (r18); Astra confirmed rounds 11–16, both policies and every number. **1** the obstruction filter uses the true distance from the centre to the segment's bounding box: per-axis gaps, the per-axis early-out, then `Σ gᵢ² > r²` in `u128`; the diagonal case (a segment parallel to Z at `x = 2⁶¹` µm, a 1 km sphere 800 m out on X and Y, 1,131.37 m away) is discarded beside the axial one (§6.2, §9, §13). **2** the route-frame distance is gated by a finite-range variant of round 16's witness (1,000 m range, 0.1 m arrival radius): requirement 8,720,290,298, not 5,005,000,000; progress of 8,700,000,000 refused 3 when faced along the route; restore's `k_dep` 615 from the same geometry (614 refused) (§12). **3** the paired carry tests move the ship's own upward position: the ship 10¹² m off a spinning planet's axis with the marker in the parent frame gives an available sample and, aligned and calibrated, refusal 14 from the full departure reframe; the unavailable and recovery test moves the ship's upward position across F4's range boundary and back; the nested-carrier test kept (§12) |
| 18 | Astra (`out/review/f6-brief-astra18.md`) | 3 (1 P2, 2 P3) | Revised (r19); Astra confirmed every number (`R_dep` 8,720,290,298 and `k_dep` 615 included), rounds 11–17, and no closure or exhaustion gap. **1** PR 1 makes the kind-3 flight fixture's quantum block equal to `quantum.json`'s overlapping fields (the Golem's spline profile, 500,000,000 mm/s, among them) and compares every mirrored field of every ship in every built-in bundle before freezing its digest; the zero-delay twin sets its delay in both sections; that the rules read kind 6 stays a separate synthetic test (§3, §12). **2** §5.2's rotating-link example is the ship 10¹² m off the spin axis in the spinning frame (sample available, departure refused 14), as in §12. **3** the diagonal witness reads `1.28 × 10¹⁸ µm² > 10¹⁸ µm²` (§9) |
