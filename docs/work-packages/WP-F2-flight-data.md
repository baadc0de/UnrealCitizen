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
    part (the F5 contract).
- **Quantum:**
  - the drive's `params` and `splineJumpParams` (drive and engage speed, both stage rates, spool, cooldown,
    calibration delay);
  - `disconnectRange`;
  - the tank's SCU capacity.

  Fuel conversion stays out (decision 6).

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
- Flight sections for the Golem, C2 and Gladius with equal section digests on Windows and Linux.
- An ignored archive test (`cargo test -p scviewer-core --test flight_data -- --ignored`) reproduces N3's §1–2 tables
  field by field: every [verified] value in the hull, IFCS, thruster (Appendix A), aerodynamics and quantum tables.

## 3. Data-match reference (decision 4) — for the owner's approval before F4 runs

The reference is fixed here, before any flight model exists, from record fields alone. F4's model must reproduce it
within the tolerances below.

**Rows.**
- A row whose every assumption has a source record **gates**.
- A row resting on an assumption with no source record is **provisional**. It is reported, not gating, until the
  owner's in-game reference capture confirms it (§8, `sc-reference-capture`).

**Frame and load.**
- Ship axes: X right, Y forward, Z up (the records' order).
- Load is the root part mass (`V /Vehicle/Parts/Part[@mass]`) alone: no cargo, fuel or crew, no loadout mass, full
  power, no damage, no spool. The records give no loaded mass (N3 §1), so every row that uses mass is provisional.

| # | Quantity, per ship | Mode | Derivation (fields) | Rule where the data is open | Status |
|---|---|---|---|---|---|
| R1 | Top forward speed | SCM | `IFCSParams.scmSpeed` | — | **gating** |
| R2 | Top forward and backward speed | boost | `boostSpeedForward`, `boostSpeedBackward` | — | **gating** |
| R3 | Top speed | maximum (`maxSpeed`) | `IFCSParams.maxSpeed` | — | **gating** |
| R4 | Angular rate limit about X, Y, Z (pitch, roll, yaw) | SCM | `maxAngularVelocity` | Two angular sets exist (`speedProfile.angularVelocity` differs) and the selector is open: SCM uses `maxAngularVelocity` | provisional |
| R5 | Linear acceleration along ±X, ±Y, ±Z | SCM | min(Σ thrust of the ports whose parsed mount axis is that direction ÷ root mass, `linearMaxAcceleration`) | A mount flag names the force direction on the ship (`+Y` main pushes forward, `−Y retro` pushes back); `main rear` is `+Y`. A port with two axis flags (`+X −Z`) contributes its full capacity to each. The profile is `thrustCapacity` (the Gladius's `thrustCapacityNew` differs, N3 §4) | provisional |
| R6 | Boost linear acceleration along ±X, ±Y, ±Z | boost | R5 × `afterburner.afterburnAccelMultiplierPositive` (per axis) | `afterburner`, not `afterburnerNew` | provisional |
| R7 | Angular acceleration limit | SCM | `rotationMaxAcceleration` | Torque needs inertia the data lacks (decision 3: the envelope controller uses this limit directly) | **gating** as a limit; any torque-derived value is out of scope |

R5 against `linearMaxAcceleration`: the field reads 400 m/s² for all three ships, while the C2's forward thrust over
mass is 68.03 m/s² (N3 §1). The declared rule (the minimum of the two) decides, so the cap binds only where thrust over
mass exceeds it.

**Measurement and tolerances.**
- Simulation rate: 60 Hz. Velocity lattice: 1 mm/s. Records: f32, about 7 significant digits.
- **Speeds (R1–R3):**
  - Measurement: the steady value after the ship has held full demand for 10 s on the axis.
  - Tolerance: one velocity quantum (1 mm/s) plus the record's f32 resolution at that magnitude, 2⁻²³ × v (0.12 mm/s
    at 1,010 m/s, 0.06 mm/s at 520 m/s).
- **Angular rates (R4):**
  - Measurement: the steady value after the ship has held full demand for 10 s on the axis.
  - Tolerance: the angular-rate quantum, which F4 sets in the register (§4 row "orientation and angular-rate
    quanta"), plus the f32 resolution.
- **Accelerations (R5, R6, R7):**
  - Measurement: Δv / Δt from rest to the first tick at or above half the axis's top speed.
  - Tolerance: 2 mm/s ÷ Δt (one quantum of rounding at each end) plus 1 ppm of the reference (the fixed-point
    rounding of mass and thrust).
- Tolerances come from these resolutions alone, never from a run.

**Shared assumptions.** The F4 model and this reference share:

| Assumption | Source record |
|---|---|
| Field order is axis order | none: R4 provisional |
| Flag sign is force direction | none: R5 and R6 provisional |
| Profile choice | none: R5 provisional for the Gladius in any case |
| Root mass | V, but the flight mass is not established: R5 and R6 provisional |
| The minimum rule | declared |

An in-game capture of each provisional quantity promotes its row to gating. It is recorded in this brief, with the
capture's provenance.

## Register (§4)

- **PR 1 adds no constants.**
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
