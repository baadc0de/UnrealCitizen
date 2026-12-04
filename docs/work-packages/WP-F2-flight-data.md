# WP-F2 — Typed flight data and pack schema

Phase 1, wave 1 (`docs/work-packages/WP-F0-phase1-plan.md`). Prep extracts typed flight, aero-surface and
quantum-drive records into the simulation pack, so rules and game code hold no flight constants. F2 owns the pack
format, the writer and the prep's simulation-pack step. The schema lands first, as its own PR, so F3 (world section)
and F10 (levels and prepared records) build on it.

## Deliverables, in order

1. **Pack v2 container (PR 1).** Lands first.
2. **Flight section (PR 2).** Typed records for the Golem, C2 and Gladius, the archive test and the data-match
   reference values.

## 1. Pack v2 container

The v1 pack is one contact frame per file (`docs/pu/simulation-pack.md`). A session in Phase 1 holds several ships and
environments, flight records and, from F3, a world. v2 is a **bundle of typed sections, each versioned on its own**:

- **Wire.** The magic is `UCPACK\0\x02`. The payload is a sequence of sections in the v1 encoding rules (fixed-width
  little-endian bincode 1). The trailer is BLAKE3 over all preceding bytes. A section is
  `{kind: u32, schema: u32, id: string, payload: bytes}`. The payload is that kind's structure at that schema version,
  in the same encoding, and is decoded completely with no trailing bytes.
- **Versioning.**
  - The container version changes only when the container's own layout changes.
  - A new section kind, or a new schema of an existing kind, is a new `(kind, schema)` pair. F3's world section is
    therefore a new kind and needs no new container version, so F3 and F10 never edit F2's format.
  - The loader refuses any `(kind, schema)` it does not know, and any v1 file. The content is the session's identity,
    so nothing in a pack may be skipped.
- **Kinds in PR 1.**
  - `vehicle` and `environment`, schema 1. The payload is v1's contact structure unchanged: frame, objects, apertures,
    poses, supports.
  - PR 2 adds `flight`.
  - *Amended by later packages:* a vehicle pack as the writer publishes it holds `vehicle`, `flight`, `quantum`
    (WP-F6, kind 6), `landing` (WP-F7, kind 9) and `interior` (WP-F8, kind 8) sections, all under the entity class, in
    that order (`docs/pu/simulation-pack.md`).
- **Identity.**
  - A section's id is the writer's source: the entity class for a ship, the `.socpak` path for an environment.
  - `(kind, id)` is unique in a bundle, and a bundle has at least one section.
  - The bundle digest (the trailer) is the session's content identity (`UcConfig.pack_digest`, unchanged).
  - Each section also has its own digest: BLAKE3 of its encoded section. The digests are printed so that both targets
    can be compared section by section.
- **Files.**
  - The writer (`scviewer sim-pack <source> <out>`) writes a one-section bundle per asset. The prep step keeps writing
    one per level, beside the `.umap`.
  - `scviewer sim-pack-merge <out> <in>...` concatenates bundles in argument order and refuses duplicate `(kind, id)`.
    It is the scenario's bundle for multi-entity sessions.
  - Wiring the merged bundle into the prepared record is left to the first package that loads a pack into the game's
    session (F1's game side, or F10), which owns that record field.
- **Consumers in PR 1:**
  - `ucsim` (`create_with_pack` decodes a bundle; the session keeps it);
  - `uc-conformance` and `uc-bot` (they take the single vehicle or environment section of a file; a merged bundle
    passed as both arguments works);
  - the C++ prep check (`FUCPrepared::SimPackDigest`: magic v2).

  The synthetic contact witnesses (`crates/uc-conformance/corpus/contact.txt`) and the LIVE witness table are
  re-baselined: the contact content is unchanged, but its digests change with the container.

**Exit check (PR 1).**
- `cargo test` for `uc-pack`, `ucsim`, `uc-conformance` and `scviewer-core`, including:
  - round trip;
  - refusal of v1, of an unknown kind or schema, of a duplicate `(kind, id)`, of a flipped byte and of trailing bytes;
  - merge order.
- `scripts/check_determinism.ps1` equal on both targets.
- Prep for `c2_hangar` writes v2 packs, and `scripts/contact_gate.ps1 -Scenario c2_hangar` passes again: same
  queries, zero disagreements.

## 2. Flight section (PR 2)

`crates/scviewer-core/src/flight_data.rs` reads, per ship, from the hull (**H**), its fitted flight controller (**F**),
quantum drive (**Q**), quantum tank (**T**) and vehicle XML (**V**), joined through the default loadout exactly as N3
did (`docs/pu/data-inventory.md` §1–2). It writes:

- **Hull:** root part mass and `maxBoundingBoxSize`.
- **IFCS:**
  - `scmSpeed`, `boostSpeedForward`, `boostSpeedBackward`, `maxSpeed`;
  - `maxAngularVelocity` and `speedProfile.angularVelocity` (both: the selector is open);
  - `linearMaxAcceleration` and `rotationMaxAcceleration`;
  - the afterburner multipliers, from both `afterburner` and `afterburnerNew` where present.
- **Thrusters, one per installed port:**
  - port name, item class and group;
  - `thrustCapacity` and `thrustCapacityNew`;
  - the raw mount-flag tokens, and their parsed signed axes.
- **Aerodynamics:**
  - base drag and lift coefficients, the multipliers, `controlSurfaceMinLinSpeed`;
  - each aero surface's name, size, orientation, offset, `peakLift`, `criticalAngle`, `fullyStalledAngle` and parent
    part. *Amended by WP-F5 PR 2 (§5.1, §13):* the surfaces are carried, and are **not** F5's input. The client's flight
    aerodynamics are a whole-ship law over the controller's `AerodynamicsParams`, so the reference model reads those
    (flight schema 2, below), and the surfaces stay for a later model.
- **Quantum:**
  - the drive's `params` and `splineJumpParams` (drive and engage speed, both stage rates, spool, cooldown,
    calibration delay);
  - `disconnectRange`;
  - the tank's SCU capacity.

  Fuel conversion stays out (decision 6). *Amended by WP-F6 PR 1 (§3):* the rules read the quantum drive from the
  `quantum` section (kind 6), which mirrors these fields with this conversion and adds every other leaf the client's
  drive reads; this block stays carried and unread, and the archive test (`tests/quantum_data.rs`) and a fixture
  test (`ucsim` `toy`) keep the two equal.

**Encoding.**
- Values are fixed-point integers in declared units:
  - mm/s and mm/s²;
  - µdeg/s and µdeg/s²;
  - grams and millinewtons;
  - mm for sizes and offsets;
  - parts per million for coefficients, multipliers and quaternion parts.
- Rounding is half away from zero, from the record's f32 value widened to f64.
- Each field keeps its record path, so the section can be audited against N3.
- Nothing is defaulted: a missing record field is an error naming the ship and path.

**Exit check (PR 2).**
- Flight sections for the Golem, C2 and Gladius with equal section digests on Windows and Linux. The writer reads the
  archive, so it runs at prep, on Windows; Linux servers consume its packs. The check is therefore that both targets
  decode each pack and re-encode every section to the same section digest.
- An ignored archive test (`cargo test -p scviewer-core --test flight_data -- --ignored`) reproduces N3's §1–2 tables
  exactly, field by field: every [verified] value in the hull, IFCS, thruster, aerodynamics and quantum tables. It
  leaves out the quantum fuel and range rows, which decision 6 keeps out of the section.
- Per port, an independent reimplementation of N3's Appendix A join must give the section's thrusters: port, item,
  group, both capacities, flags and axes.

## 3. Data-match reference (decision 4) — approved as provisional

The reference is fixed here, before any flight model exists, from record fields alone. F4's reference model must
pass the gating rows within the tolerances below; the provisional rows are measured and reported.

**Approved as provisional (owner, 2026-11-30; D21).** Our own atmospheric model will replace the flight model, and
game data may verify the networking core and the rules. *Working interpretation, reversible by the owner* (WP-F0
decision 4):
- The reference verifies the rules on Phase 1's reference model. It is not a fidelity target; the replacement gets its
  own acceptance.
- The gating rows (R1–R3, R7) gate F4 and the Phase 1 gate, because no unsourced assumption enters them: R1–R3 read
  scalar fields, and R7's three components are equal for each ship (400), so the angular axis mapping below cannot
  change it. A ship with unequal components would have a provisional R7.
- The provisional rows (R4–R6) stay reported. No in-game capture is planned to promote them.

**Rows.**
- A row whose every assumption has a source record **gates**.
- A row resting on an assumption with no source record is **provisional**: reported, not gating. An in-game capture
  could promote it (§8, `sc-reference-capture`), but none is planned (above).

**Frame and load.**
- **Axes.** The records use CryEngine ship axes: X right, Y forward, Z up. The pack frame (contact sections, and so the
  rules) is X forward, Y right, Z up.
- **The writer's conversion** (`sim_pack.rs` `cry()` then `canonical()`) maps a record vector `(x, y, z)` to pack
  `(y, x, z)`:
  - main thrust flagged record `+Y` pushes along pack `+X`;
  - a record `±X` flag maps to pack `±Y`;
  - `±Z` is unchanged.
- **Flight section.** The section stores its vectors in the pack frame, converted this way, so all sections share one
  frame. Two exceptions keep the record's order (named `_record`):
  - `maxBoundingBoxSize`: its axis convention is not established. Beside the contact hulls' extents, the C2's and the
    Golem's resemble (forward, right, up) and the Gladius's (right, forward, up), which is suggestive only.
  - The aero surfaces' `orientation` angles: their rotation order is not established, so they cannot be carried
    through the reflection. F5 declares it.
- **Angular quantities.** The swap is a reflection, so the sense of a rotation reverses. Only limit magnitudes are used
  here. A record angular triple `(x, y, z)` gives the limit about pack X (roll) = record y, pack Y (pitch) = record x,
  and pack Z (yaw) = record z.
- **Rows** below name pack axes.
- Load is the root part mass (`V /Vehicle/Parts/Part[@mass]`) alone: no cargo, fuel or crew, no loadout mass, full
  power, no damage, no spool. The records give no loaded mass (N3 §1), so every row that uses mass is provisional.

| # | Quantity, per ship | Mode | Derivation (fields) | Rule where the data is open | Status |
|---|---|---|---|---|---|
| R1 | Top forward (pack +X) speed | SCM | `IFCSParams.scmSpeed` | — | **gating** (the limit only, not how fast it is reached) |
| R2 | Top forward and backward (pack ±X) speed | boost | `boostSpeedForward`, `boostSpeedBackward` | — | **gating** (the limit only) |
| R3 | Top speed | maximum (`maxSpeed`) | `IFCSParams.maxSpeed` | — | **gating** (the limit only) |
| R4 | Angular rate limit about pack X, Y, Z (roll, pitch, yaw) | SCM | `maxAngularVelocity`, mapped as above | Two angular sets exist (`speedProfile.angularVelocity` differs) and the selector is open: SCM uses `maxAngularVelocity` | provisional |
| R5 | Linear acceleration along pack ±X, ±Y, ±Z | SCM | min(Σ thrust of the ports assigned to that direction ÷ root mass, `linearMaxAcceleration`) | See "Port assignment" below. The profile is `thrustCapacity` (the Gladius's `thrustCapacityNew` differs, N3 §4) | provisional |
| R6 | Boost linear acceleration along pack ±X, ±Y, ±Z | boost | R5 × the afterburner multiplier of that axis and sign: `afterburnAccelMultiplierPositive` for a + direction, `…Negative` for a − direction (record axis mapped as above) | `afterburner`, not `afterburnerNew` | provisional |
| R7 | Angular acceleration limit about pack X, Y, Z | SCM | `rotationMaxAcceleration`, mapped as above | Torque needs inertia the data lacks (decision 3: the envelope controller uses this limit directly) | **gating** as a limit; any torque-derived value is out of scope |

**Port assignment** (declared; R5 and R6 are provisional on it). A port's thrust goes to the pack directions named
below, at full capacity, with the direction from its record flags mapped to the pack frame:

1. A port flagged `retro` is counted for pack −X (backward) only, whatever its axis flags. This is a declared choice,
   not a reading of the data: the records do not say what a retro port's axis flags mean. The Gladius's retro ports
   carry only record `+X` / `−X`, so counting flags alone would give it no backward thrust at all; the Golem's carry
   `−Y`, which agrees. If the flags mean lateral force, the in-game capture of the Gladius's backward and lateral
   acceleration shows it, and the rule changes before those rows gate.
2. A port flagged `main rear` pushes pack +X.
3. Any other port pushes along each of its axis flags: `+Y` (record) maps to pack +X, `±X` (record) to pack ±Y, and
   `±Z` stays. A port with two axis flags (record `+X −Z`) contributes its full capacity to each.

A pack direction that no port reaches under these rules has **no reference acceleration**: its R5 and R6 rows read 0
and are reported as not derivable. N3's tables give every ship a port for
each of the six directions under these rules (rule 1 supplies the Gladius's backward thrust), so none is expected. The flight section's test lists the assignment per ship.

R5 against `linearMaxAcceleration`: the field reads 400 m/s² for all three ships, while the C2's forward thrust over
mass is 68.03 m/s² (N3 §1). The declared rule (the minimum of the two) decides, so the cap binds only where thrust over
mass exceeds it.

**The R5 values these rules give** (m/s², from the flight sections; `cargo test -p scviewer-core --test flight_data --
--ignored --nocapture`, `viewer/verification/WP-F2.md`). No direction reaches the 400 m/s² cap.

| Ship | +X (forward) | −X (backward) | +Y (right) | −Y (left) | +Z (up) | −Z (down) |
|---|---:|---:|---:|---:|---:|---:|
| C2 | 68.0316 | 5.7259 | 41.6623 | 41.6623 | 44.2423 | 34.2699 |
| Golem | 107.8059 | 48.6875 | 65.0996 | 65.0996 | 75.7039 | 45.3646 |
| Gladius | 95.7324 | 3.9545 | 108.1314 | 108.1314 | 66.9385 | 108.1314 |

The Gladius's lateral and downward figures include the record `+X −Z` style ports counted on both axes (rule 3), and
its backward figure is rule 1 alone: both are the rows an in-game capture most needs to confirm.

**Measurement and tolerances.**
- Simulation rate: 60 Hz. Velocity lattice: 1 mm/s. Records: f32, about 7 significant digits.
- **Limit rows (R1–R4): the procedure.** The ship starts at rest and full demand is held on the axis, with the rate
  sampled every tick. The *band* is the reference limit ± the row's tolerance; *q* is the row's quantum (1 mm/s, or
  q_ω). The run ends at the first of:
  1. **Overshoot.** A tick above the band fails the row.
  2. **Hold.** After the first tick inside the band, the rate must stay inside it for the next 600 ticks (10 s). Any
     tick outside fails the row; the full 600 ticks inside pass it.
  3. **Stall.** Before the band is reached, 3,600 ticks (60 s) in which the rate has not risen by at least q fail the
     row.

  The run always ends: below the band the rate must rise by q each 60 s, so it reaches the band within
  (limit ÷ q) × 60 s or stalls. A pass holds for its observed window (10 s in the band). No finite run proves more,
  and none is claimed. A departure after that window, under continued demand, is outside what this row tests.
  - These rows test the limit, not the approach. The stall bound only excludes a model that no longer climbs: one
    quantum per minute is far below any acceleration in the table. The slowest derivable is 3.95 m/s², the Gladius
    backward (2 × 96,000 N ÷ 48,552 kg).
  - The provisional acceleration rows report how long the approach took.
- **Speeds (R1–R3):** tolerance one velocity quantum (1 mm/s) plus the record's f32 resolution at that magnitude,
  2⁻²³ × v (0.12 mm/s at 1,010 m/s, 0.06 mm/s at 520 m/s).
- **Angular rates (R4):** tolerance one angular-rate quantum q_ω, which F4 sets in the register (§4 row "orientation
  and angular-rate quanta"), plus the f32 resolution.
- **Linear accelerations (R5, R6):**
  - Measurement: Δv / Δt from rest to the first tick at or above half the axis's top speed in that mode.
  - Tolerance: 2 mm/s ÷ Δt (one quantum of rounding at each end) plus 1 ppm of the reference (the fixed-point
    rounding of mass and thrust).
- **Angular acceleration (R7):**
  - Measurement: Δω / Δt over the first tick of full demand from rest (Δt = 1/60 s). The window does not depend on R4:
    the smallest authored angular rate of any of the three ships, in either set and on any axis, is 18 °/s (the C2,
    N3 §1), and R7 × one tick is 6.67 °/s. So no rate limit can bind inside the window, whichever set or axis mapping
    applies.
  - Tolerance: 2 q_ω ÷ Δt plus 1 ppm of the reference.
- Tolerances come from these resolutions alone, never from a run.

**Shared assumptions.** The F4 model and this reference share:

| Assumption | Source record |
|---|---|
| Field order is axis order (record x, y, z → pack Y, X, Z) | the writer's frame conversion for geometry; for angular fields none: R4 provisional; R7 unaffected while its three components are equal |
| Port assignment (flag sign is force direction; `retro` pushes backward) | none: R5 and R6 provisional |
| Profile choice | none: R5 provisional for the Gladius in any case |
| Root mass | V, but the flight mass is not established: R5 and R6 provisional |
| The minimum rule | declared |

### Flight schema 2 (WP-F5 PR 2, §5.2)

*Owner decision 2026-12-01:* flight schema 2, a new `(kind 3, schema 2)` pair, is schema 1 unchanged followed by an
extension holding **every** leaf the client's flight model reads from the ship records that schema 1 does not: the U
leaves the reference model's aerodynamics use (the maximum lift and drag coefficients, the landing gear's, the
induced-drag factor and the five `BezierCurve`s) and every C leaf carried unused (afterburner capacitor, jerk profile,
limiters, proximity assist, turbulence, fuel, damage, per-surface and per-thruster fields, the capacitor records the
afterburner references).
- **The inventory** is `crates/scviewer-core/src/flight_inventory.rs` (WP-F5 Appendix A): each path of `IFCSParams`,
  `AeroSurface`, `SCItemThrusterParams` and `CapacitorAssignmentInputOutputDef`, classed S1 (schema 1), U, C, X (not
  carried, with its reason) or Z (checked and not stored), with its pack type and the source type the record schema
  declares.
- **Encoding:** the record's raw `f32` bits for every floating leaf (triples and pairs in record order, never mapped to
  the pack frame), `u8` flags, `u32` enumeration codes into a committed table, curves as a flag, a `u32` count (at
  most 63) and their points' bits, `u32` list counts. The decoder checks finiteness, each leaf's sign rule, flags,
  codes, counts and integer ranges (`Section::validate`, shared with encoding and in-memory admission).
- **The archive test** (`cargo test -p scviewer-core --test flight_inventory -- --ignored`) walks each record type's
  schema from its root and compares it with the inventory both ways, checks the records' layouts and Z constraints,
  and compares every S1 leaf through an independent reimplementation of this brief's conversion and every U and C leaf
  bit for bit, for the three ships.
- The reference and substitute models require `(flight, 2)`; a schema-1 pack is refused before play. Schema 1 still
  decodes.

If the owner asks for one, an in-game capture can test a provisional row's assumption. A capture that confirms it
promotes the row to gating. One that disagrees keeps the row provisional, and the reference is revised. Either way it
is recorded in this brief, with the capture's provenance.

## Register (§4)

- **PR 1 adds no constants.**
- **WP-F5 PR 2:** flight schema 2 stores its new leaves as raw `f32` bits, so it adds no storage unit; its rows are
  in `docs/04-persistent-universe.md` §4 (WP-F5 §9).
- **PR 2's fixed-point units:**
  - they are new rows in the register (§4), adopted with this brief;
  - they are storage units only (no lattice change);
  - the conversions are exact to the stated quantum.

## Not in F2

These come later in Phase 1:
- the world section (F3);
- loading a pack into the game's session (F1, F9);
- the prepared record's merged scenario bundle (the first package that loads it);
- quantum fuel (decision 6);
- the flight model (F4).
